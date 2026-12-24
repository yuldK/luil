#include "luil/app/app_host.h"
#include "luil/app/color_picker_popup.h"
#include "luil/app/date_picker_popup.h"
#include "luil/app/frame_render.h"
#include "luil/app/menu_popup.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/ui_tree.h"

#include "host/frame_state.h"
#include "host/text_edit_menu.h"
#include "luil/text/string_table.h"
#include "luil/ui/breadcrumb_element.h"
#include "luil/ui/combo_box_element.h"
#include "luil/ui/markdown_element.h"
#include "luil/ui/virtual_list_element.h"
#include "ui/image_backing.h"

#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// `ui_tree`가 배치에 쓴 스타일을 들고 다니는 계약이다 (theme-preset-design.md의 "스타일이 닿는 길").
namespace {
    using namespace std::chrono_literals;

    constexpr luil::ui_element_kind kind_probe { luil::application_element_kind(0) };

    constexpr luil::ui_color tree_window { luil::make_ui_color(26, 27, 38) };
    constexpr luil::ui_color frame_window { luil::make_ui_color(90, 20, 20) };
    constexpr luil::ui_color popup_window { luil::make_ui_color(20, 90, 40) };

    // 내장값과 확실히 다른 스타일이다. 바탕색과 본문 크기로 어느 스타일이 닿았는지를 읽는다.
    [[nodiscard]] std::shared_ptr<luil::ui_style> make_style(const float body_font_size, const luil::ui_color window)
    {
        auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
        style->metrics.body_font_size = body_font_size;
        style->dark.window_background = window;
        style->popup.corner = luil::popup_corner::round;
        style->text.wrap_policy = luil::text::line_break_policy::unicode;
        return style;
    }

    struct probe_record
    {
        float arranged_font_size { 0.0f };
        float drawn_font_size { 0.0f };
        const luil::ui_style* arranged_style { nullptr };
        luil::ui_color drawn_window { 0 };
        luil::text::line_break_policy drawn_wrap { luil::text::line_break_policy::hangul_words };
    };

    // 배치가 받은 치수와 그리기가 받은 치수를 적기만 하는 element다. 글꼴 없이 "잰 값과 그린 값"을 견준다.
    class style_probe final : public luil::ui_element
    {
    public:
        explicit style_probe(probe_record& record)
            : ui_element { luil::ui_element_id { kind_probe, u8"probe" } }
            , record_ { record }
        {
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            record_.arranged_font_size = context.measure().style_metrics().body_font_size;
            record_.arranged_style = context.style;
        }

        void draw(luil::draw_context& context, const luil::interaction_snapshot&) const override
        {
            record_.drawn_font_size = context.metrics.body_font_size;
            record_.drawn_window = context.palette.window_background;
            record_.drawn_wrap = context.wrap_policy;
        }

    private:
        probe_record& record_;
    };

    constexpr luil::rect_f main_slot { 0.0f, 0.0f, 200.0f, 120.0f };

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> probe_tree(probe_record& record, const std::shared_ptr<const luil::ui_style>& style)
    {
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<style_probe>(record), main_slot, 1.0f, {}, style));
    }

    [[nodiscard]] luil::render_options dark_options()
    {
        luil::render_options options {};
        options.width = 200;
        options.height = 120;
        options.theme = luil::color_theme::dark;
        return options;
    }

    [[nodiscard]] luil::ui_color pixel(const luil::ui_image& image, const int x, const int y)
    {
        std::uint8_t rgba[4] {};
        const SkImageInfo info { SkImageInfo::Make(1, 1, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType) };
        REQUIRE(image.backing()->image->readPixels(info, rgba, 4, x, y));
        return luil::make_ui_color(rgba[0], rgba[1], rgba[2], rgba[3]);
    }

    [[nodiscard]] luil::menu_config small_menu(std::u8string owner)
    {
        luil::menu_config menu {};
        menu.owner = std::move(owner);
        menu.items = { { .key = u8"open", .label = u8"파일 열기" }, { .key = u8"save", .label = u8"다른 이름으로 저장" } };
        return menu;
    }

    // 잰 글 크기를 적는 고정 폭 측정기다.
    [[nodiscard]] luil::text_measurer recording_measurer(std::shared_ptr<std::vector<float>> sizes)
    {
        return [sizes = std::move(sizes)](const std::u8string_view text, const float pixel_size) {
            sizes->push_back(pixel_size);
            return static_cast<float>(text.size()) * pixel_size / 2.0f;
        };
    }

    // tree에 스타일을 실은 frame을 게시하는 driver다.
    class styled_driver final : public luil::logic_driver
    {
    public:
        explicit styled_driver(std::shared_ptr<const luil::ui_style> style)
            : style_ { std::move(style) }
        {
        }

        void handle(luil::app_message) override
        {
            closed_.store(true);
        }

        [[nodiscard]] std::shared_ptr<const luil::ui_frame> make_frame() override
        {
            auto frame { std::make_shared<luil::ui_frame>() };
            frame->tree = probe_tree(record_, style_);
            return frame;
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { 0 };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed_.load();
        }

        void stop_workers() override
        {
        }

    private:
        std::shared_ptr<const luil::ui_style> style_ {};
        probe_record record_ {};
        std::atomic<bool> closed_ { false };
    };
}

TEST_CASE("A tree carries the style it was arranged with", "[ui][style][tree-style]")
{
    const std::shared_ptr<const luil::ui_style> style { make_style(20.0f, tree_window) };
    probe_record record {};

    SECTION("shared_ptr로 넘기면 그 포인터를 싣는다")
    {
        const auto tree { probe_tree(record, style) };
        REQUIRE(tree->style() == style);
        REQUIRE(record.arranged_style == style.get());
        REQUIRE(record.arranged_font_size == 20.0f);
    }

    SECTION("직접 배치한 tree는 생성자로 싣는다")
    {
        const luil::ui_tree tree { std::make_unique<style_probe>(record), style };
        REQUIRE(tree.style() == style);
        REQUIRE(luil::ui_tree { std::make_unique<style_probe>(record) }.style() == nullptr);
    }

    SECTION("생 포인터는 사본을 싣는다")
    {
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<style_probe>(record), main_slot, 1.0f, {}, nullptr, style.get()) };
        REQUIRE(tree.style() != nullptr);
        REQUIRE(tree.style().get() != style.get());
        REQUIRE(*tree.style() == *style);
        REQUIRE(record.arranged_font_size == 20.0f);
    }

    SECTION("치수를 함께 주면 사본의 치수가 그것이다")
    {
        luil::ui_metrics metrics { style->metrics };
        metrics.body_font_size = 17.0f;
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<style_probe>(record), main_slot, 1.0f, {}, &metrics, style.get()) };
        REQUIRE(tree.style() != nullptr);
        REQUIRE(tree.style()->metrics == metrics);
        REQUIRE(tree.style()->dark == style->dark);
        REQUIRE(record.arranged_font_size == 17.0f);
        REQUIRE(style->metrics.body_font_size == 20.0f);
    }

    SECTION("치수만 주거나 아무것도 주지 않으면 싣지 않는다")
    {
        const luil::ui_tree measured { luil::make_arranged_tree(std::make_unique<style_probe>(record), main_slot, 1.0f, {}, &style->metrics) };
        REQUIRE(measured.style() == nullptr);
        REQUIRE(record.arranged_font_size == 20.0f);
        const luil::ui_tree plain { luil::make_arranged_tree(std::make_unique<style_probe>(record), main_slot, 1.0f) };
        REQUIRE(plain.style() == nullptr);
        REQUIRE(record.arranged_font_size == luil::default_ui_style().metrics.body_font_size);
        REQUIRE(probe_tree(record, nullptr)->style() == nullptr);
    }
}

TEST_CASE("A tree is drawn with the style it was measured with", "[ui][style][tree-style][frame-render]")
{
    probe_record record {};
    luil::ui_frame frame {};

    SECTION("tree에만 실은 스타일이 팔레트와 치수가 된다")
    {
        frame.tree = probe_tree(record, make_style(20.0f, tree_window));
        const luil::ui_image image { luil::render_frame(frame, dark_options()) };
        REQUIRE(record.drawn_font_size == record.arranged_font_size);
        REQUIRE(record.drawn_font_size == 20.0f);
        REQUIRE(record.drawn_window == tree_window);
        REQUIRE(record.drawn_wrap == luil::text::line_break_policy::unicode);
        REQUIRE(pixel(image, 5, 5) == tree_window);
    }

    SECTION("frame에 다른 스타일이 실려도 tree의 것이 앞선다")
    {
        frame.style = make_style(9.0f, frame_window);
        frame.tree = probe_tree(record, make_style(20.0f, tree_window));
        const luil::ui_image image { luil::render_frame(frame, dark_options()) };
        REQUIRE(record.drawn_font_size == 20.0f);
        REQUIRE(pixel(image, 5, 5) == tree_window);
    }

    SECTION("치수를 덮어 배치한 tree도 그 치수로 그린다")
    {
        const std::shared_ptr<const luil::ui_style> style { make_style(20.0f, tree_window) };
        luil::ui_metrics metrics { style->metrics };
        metrics.body_font_size = 17.0f;
        frame.style = style;
        frame.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<style_probe>(record), main_slot, 1.0f, {}, &metrics, style.get()));
        static_cast<void>(luil::render_frame(frame, dark_options()));
        REQUIRE(record.arranged_font_size == 17.0f);
        REQUIRE(record.drawn_font_size == 17.0f);
    }

    SECTION("스타일을 싣지 않은 tree는 frame의 스타일로 그린다")
    {
        frame.style = make_style(9.0f, frame_window);
        frame.tree = probe_tree(record, nullptr);
        const luil::ui_image image { luil::render_frame(frame, dark_options()) };
        REQUIRE(record.drawn_font_size == 9.0f);
        REQUIRE(pixel(image, 5, 5) == frame_window);
    }
}

TEST_CASE("A popup drawn over the main tree uses the style its own tree carries", "[ui][style][tree-style][frame-render]")
{
    probe_record main_record {};
    probe_record own_record {};
    probe_record follower_record {};
    const auto popup_of = [](const std::u8string& id, const float x, probe_record& record, const std::shared_ptr<const luil::ui_style>& style) {
        luil::ui_popup popup {};
        popup.id = id;
        popup.x = x;
        popup.y = 20.0f;
        popup.width = 40.0f;
        popup.height = 40.0f;
        popup.border = false;
        popup.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<style_probe>(record), { 0.0f, 0.0f, 40.0f, 40.0f }, 1.0f, {}, style));
        return popup;
    };

    luil::ui_frame frame {};
    frame.tree = probe_tree(main_record, make_style(20.0f, tree_window));
    frame.popups.push_back(popup_of(u8"own", 20.0f, own_record, make_style(16.0f, popup_window)));
    // 뒤에 그리는 popup이 앞 popup의 문맥을 물려받지 않는다.
    frame.popups.push_back(popup_of(u8"follower", 100.0f, follower_record, nullptr));
    const luil::ui_image image { luil::render_frame(frame, dark_options()) };

    REQUIRE(main_record.drawn_font_size == 20.0f);
    REQUIRE(own_record.drawn_font_size == 16.0f);
    REQUIRE(own_record.drawn_window == popup_window);
    REQUIRE(follower_record.drawn_font_size == 20.0f);
    REQUIRE(follower_record.drawn_window == tree_window);
    REQUIRE(pixel(image, 40, 40) == popup_window);
    REQUIRE(pixel(image, 120, 40) == tree_window);
    REQUIRE(pixel(image, 5, 110) == tree_window);
}

TEST_CASE("The frame style reads the drawn tree before the frame", "[style][tree-style]")
{
    probe_record record {};
    const std::shared_ptr<const luil::ui_style> carried { make_style(20.0f, tree_window) };
    const std::shared_ptr<const luil::ui_style> framed { make_style(9.0f, frame_window) };
    const auto styled { probe_tree(record, carried) };
    const auto plain { probe_tree(record, nullptr) };
    luil::frame_state state {};
    state.theme = luil::color_theme::dark;
    state.style = framed.get();

    state.tree = styled.get();
    REQUIRE(&luil::frame_style(state) == carried.get());
    REQUIRE(luil::frame_palette(state).window_background == tree_window);
    state.tree = plain.get();
    REQUIRE(&luil::frame_style(state) == framed.get());
    state.style = nullptr;
    REQUIRE(&luil::frame_style(state) == &luil::default_ui_style());
}

TEST_CASE("A published frame carries the main tree's style", "[style][tree-style]")
{
    probe_record record {};
    const std::shared_ptr<const luil::ui_style> carried { make_style(20.0f, tree_window) };
    auto frame { std::make_shared<luil::ui_frame>() };

    SECTION("frame에 없으면 tree의 것을 실은 사본이다")
    {
        frame->tree = probe_tree(record, carried);
        const std::shared_ptr<const luil::ui_frame> published { luil::with_tree_style(frame) };
        REQUIRE(published != frame);
        REQUIRE(published->style == carried);
        REQUIRE(published->tree == frame->tree);
        REQUIRE(frame->style == nullptr);
    }

    SECTION("값이 다르면 tree의 것이다")
    {
        frame->style = make_style(9.0f, frame_window);
        frame->tree = probe_tree(record, carried);
        REQUIRE(luil::with_tree_style(frame)->style == carried);
    }

    SECTION("같은 포인터거나 같은 값이면 받은 frame 그대로다")
    {
        frame->tree = probe_tree(record, carried);
        frame->style = carried;
        REQUIRE(luil::with_tree_style(frame) == frame);
        const std::shared_ptr<const luil::ui_style> same { std::make_shared<const luil::ui_style>(*carried) };
        frame->style = same;
        REQUIRE(luil::with_tree_style(frame) == frame);
        REQUIRE(luil::published_style(*frame) == same);
    }

    SECTION("tree가 싣지 않았거나 tree가 없으면 그대로다")
    {
        frame->style = make_style(9.0f, frame_window);
        REQUIRE(luil::with_tree_style(frame) == frame);
        frame->tree = probe_tree(record, nullptr);
        REQUIRE(luil::with_tree_style(frame) == frame);
        REQUIRE(luil::with_tree_style(nullptr) == nullptr);
    }
}

TEST_CASE("The app host publishes frames that carry the main tree's style", "[style][tree-style][host]")
{
    const std::shared_ptr<const luil::ui_style> style { make_style(20.0f, tree_window) };
    styled_driver driver { style };
    luil::app_host host { luil::app_host::config {}, driver, nullptr };
    const auto deadline { std::chrono::steady_clock::now() + 3s };
    std::shared_ptr<const luil::ui_frame> frame {};
    while (frame == nullptr && std::chrono::steady_clock::now() < deadline)
    {
        frame = host.acquire_frame();
        std::this_thread::sleep_for(1ms);
    }
    REQUIRE(frame != nullptr);
    REQUIRE(frame->style == style);
}

TEST_CASE("Menu popups measure, round and arrange with the given style", "[ui][style][tree-style][menu-popup]")
{
    const std::shared_ptr<const luil::ui_style> style { make_style(20.0f, tree_window) };
    constexpr float scale { 1.5f };
    const auto sizes { std::make_shared<std::vector<float>>() };
    luil::menu_popup_config config {};
    config.id = u8"menu";
    config.scale = scale;
    config.measurer = recording_measurer(sizes);
    config.style = style;

    SECTION("잰 크기가 그리는 tree의 본문 크기다")
    {
        const luil::ui_popup popup { luil::make_menu_popup(small_menu(u8"file"), config) };
        REQUIRE(popup.tree->style() == style);
        REQUIRE(popup.corner == luil::popup_corner::round);
        REQUIRE(sizes->empty() == false);
        for (const float size : *sizes)
            REQUIRE(size == luil::scaled_font_size(popup.tree->style()->metrics.body_font_size, scale));
        REQUIRE(popup.width == luil::menu_element::width_for(small_menu(u8"file"), recording_measurer(sizes), 20.0f, scale));
    }

    SECTION("config의 칸은 스타일을 덮는다")
    {
        config.font_size = 9.0f;
        config.corner = luil::popup_corner::square;
        const luil::ui_popup popup { luil::make_menu_popup(small_menu(u8"file"), config) };
        REQUIRE(popup.corner == luil::popup_corner::square);
        REQUIRE(sizes->front() == luil::scaled_font_size(9.0f, scale));
    }

    SECTION("비우면 내장 스타일이고 tree에 싣지 않는다")
    {
        config.style = nullptr;
        const luil::ui_popup popup { luil::make_menu_popup(small_menu(u8"file"), config) };
        REQUIRE(popup.tree->style() == nullptr);
        REQUIRE(popup.corner == luil::default_ui_style().popup.corner);
        REQUIRE(sizes->front() == luil::scaled_font_size(luil::default_ui_style().metrics.body_font_size, scale));
    }

    SECTION("하위 메뉴는 부모 popup의 스타일을 잇는다")
    {
        const luil::ui_popup parent { luil::make_menu_popup(small_menu(u8"file"), config) };
        luil::menu_popup_config child {};
        child.id = u8"submenu";
        child.measurer = recording_measurer(sizes);
        sizes->clear();
        const luil::ui_popup submenu { luil::make_submenu_popup(parent, u8"open", small_menu(u8"recent"), child, { 0.0f, 0.0f, 800.0f, 600.0f }) };
        REQUIRE(submenu.tree->style() == style);
        REQUIRE(submenu.corner == luil::popup_corner::round);
        REQUIRE(sizes->front() == luil::scaled_font_size(20.0f, 1.0f));

        const std::shared_ptr<const luil::ui_style> own { make_style(16.0f, popup_window) };
        child.style = own;
        REQUIRE(luil::make_submenu_popup(parent, u8"open", small_menu(u8"recent"), child, { 0.0f, 0.0f, 800.0f, 600.0f }).tree->style() == own);
    }
}

TEST_CASE("Color and date picker popups round and arrange with the given style", "[ui][style][tree-style][menu-popup]")
{
    const std::shared_ptr<const luil::ui_style> style { make_style(20.0f, tree_window) };

    SECTION("색 고르기")
    {
        luil::color_picker_popup_config config {};
        config.id = u8"color";
        REQUIRE(luil::make_color_picker_popup({}, config).tree->style() == nullptr);
        config.style = style;
        const luil::ui_popup popup { luil::make_color_picker_popup({}, config) };
        REQUIRE(popup.tree->style() == style);
        REQUIRE(popup.corner == luil::popup_corner::round);
        config.corner = luil::popup_corner::square;
        REQUIRE(luil::make_color_picker_popup({}, config).corner == luil::popup_corner::square);
    }

    SECTION("날짜 고르기")
    {
        luil::date_picker_popup_config config {};
        config.id = u8"date";
        REQUIRE(luil::make_date_picker_popup({}, config).tree->style() == nullptr);
        config.style = style;
        const luil::ui_popup popup { luil::make_date_picker_popup({}, config) };
        REQUIRE(popup.tree->style() == style);
        REQUIRE(popup.corner == luil::popup_corner::round);
        config.corner = luil::popup_corner::square;
        REQUIRE(luil::make_date_picker_popup({}, config).corner == luil::popup_corner::square);
    }
}

TEST_CASE("The suggestion popup of a combo box takes the style the combo box was arranged with", "[ui][style][tree-style][combo]")
{
    luil::combo_box_config config {};
    config.open = true;
    config.popup_height = 400.0f;
    config.suggestions.items = std::make_shared<const std::vector<luil::combo_suggestion>>(
        std::vector<luil::combo_suggestion> { { u8"a", u8"a" }, { u8"b", u8"b" }, { u8"c", u8"c" } }
    );
    const auto popup_of = [&config](const luil::ui_style* const style, const luil::ui_metrics* const metrics) {
        luil::combo_box_element combo { { kind_probe, u8"repo" }, {}, config };
        combo.arrange({ .slot = { 0.0f, 0.0f, 200.0f, 24.0f }, .scale = 1.0f, .metrics = metrics, .style = style });
        return combo.suggestion_popup();
    };

    // 스타일 없이 배치하면 내장 치수이고 tree에 내장 스타일을 박지 않는다.
    const luil::ui_popup plain { popup_of(nullptr, nullptr) };
    REQUIRE(plain.tree->style() == nullptr);
    REQUIRE(plain.height == 72.0f);

    const std::shared_ptr<luil::ui_style> style { make_style(20.0f, tree_window) };
    style->metrics.controls.row_height = 40.0f;
    const luil::ui_popup styled { popup_of(style.get(), nullptr) };
    REQUIRE(styled.height == 120.0f);
    REQUIRE(styled.tree->style() != nullptr);
    REQUIRE(*styled.tree->style() == *style);
    const luil::ui_element* const row { styled.tree->find(luil::virtual_list_row_id(u8"repo:suggestions", u8"b")) };
    REQUIRE(row != nullptr);
    REQUIRE(row->bounds().height == 40.0f);

    // 배치가 치수를 따로 받았으면 popup도 그 치수다.
    luil::ui_metrics metrics { style->metrics };
    metrics.controls.row_height = 30.0f;
    const luil::ui_popup measured { popup_of(style.get(), &metrics) };
    REQUIRE(measured.height == 90.0f);
    REQUIRE(measured.tree->style()->metrics == metrics);
}

TEST_CASE("The parts of a breadcrumb take the frames measured with the arranging context", "[ui][style][tree-style][breadcrumb]")
{
    // 글 폭은 바이트마다 글자 크기의 절반이라 글꼴이 없어도 같다.
    const luil::text_measurer measurer { [](const std::u8string_view text, const float pixel_size) { return static_cast<float>(text.size()) * pixel_size / 2.0f; } };
    const std::shared_ptr<luil::ui_style> style { make_style(20.0f, tree_window) };
    style->metrics.controls.row_height = 40.0f;

    luil::breadcrumb_config config {};
    config.owner = u8"path";
    config.segments = { { u8"users", u8"Users", false }, { u8"report", u8"report", false } };
    const float height { luil::breadcrumb_element::height_for(config, style->metrics) };
    REQUIRE(height == 40.0f);
    luil::breadcrumb_element bar { config };
    bar.arrange({ .slot = { 0.0f, 0.0f, 300.0f, height }, .scale = 1.0f, .measurer = &measurer, .style = style.get() });

    // 조각 폭은 잰 글에 양옆 여백 6을 더한 값이고, 높이는 막대가 받은 자리의 높이다.
    const auto frame_of = [&bar](const std::u8string_view key) {
        for (const std::unique_ptr<luil::ui_element>& part : bar.children())
            if (part->id() == luil::breadcrumb_segment_id(u8"path", key))
                return part->bounds();
        return luil::rect_f {};
    };
    REQUIRE(frame_of(u8"users").width == 42.0f);
    REQUIRE(frame_of(u8"users").height == 40.0f);
    REQUIRE(frame_of(u8"report").width == 48.0f);
    REQUIRE(frame_of(u8"report").height == 40.0f);
}

TEST_CASE("The text edit menu takes the given style", "[ui][style][tree-style][text-edit-menu]")
{
    const luil::string_lookup strings { luil::text_edit_menu_strings(u8"ko") };
    const luil::text_input_snapshot value { .text = u8"abc", .caret = 3, .anchor = 0 };
    const std::shared_ptr<const luil::ui_style> style { make_style(40.0f, tree_window) };

    const float plain_height { luil::text_edit_menu_height() };
    const float styled_height { luil::text_edit_menu_height(false, style.get()) };
    REQUIRE(styled_height > plain_height);
    REQUIRE(luil::make_text_edit_menu(value, strings, 288.0f, plain_height, 1.0f)->style() == nullptr);

    const auto tree { luil::make_text_edit_menu(value, strings, 288.0f, styled_height, 1.0f, style) };
    REQUIRE(tree->style() == style);
    const luil::ui_element* const button { tree->find({ luil::ui_element_kind::menu_item, u8"copy" }) };
    REQUIRE(button != nullptr);
    REQUIRE(button->bounds().height >= 64.0f);
}

TEST_CASE("A markdown tooltip carries the given style", "[ui][style][tree-style][markdown]")
{
    // 줄바꿈이 스타일을 따르는지는 글꼴이 있어야 읽힌다 (`text_layout_native_tests.cpp`).
    const luil::markdown_config config { .text = u8"help" };
    const std::shared_ptr<const luil::ui_style> style { make_style(12.0f, tree_window) };

    REQUIRE(luil::make_markdown_tooltip(config, 100.0f).content->style() == nullptr);
    REQUIRE(luil::make_markdown_tooltip(config, 100.0f, {}, style).content->style() == style);
}

// 시스템 글자를 키운 화면에서 두 데모의 글이 잘리거나 겹치지 않고, 문장이 폭 끝에서 줄지 않는지 본다.
//  - 글의 폭과 높이는 실제 글꼴이 정하므로 core test가 아니라 이 test 실행 파일에서 본다.

#include "demo/basics_page.h"
#include "demo/files_page.h"
#include "demo/gallery_page.h"
#include "demo/groups_page.h"
#include "demo/images_page.h"
#include "demo/ink_page.h"
#include "demo/inspector_page.h"
#include "demo/lists_page.h"
#include "demo/network_page.h"
#include "demo/popups_page.h"
#include "demo/rich_text_page.h"
#include "demo/shell_menu.h"
#include "demo/tabs_page.h"
#include "demo/theme_page.h"
#include "demo/toasts_page.h"
#include "demo/webview_page.h"
#include "demo/windows_page.h"
#include "demo/workbench_page.h"
#include "demo/zoom_page.h"
#include "mobile_demo/basics_page.h"
#include "mobile_demo/device_page.h"
#include "mobile_demo/files_page.h"
#include "mobile_demo/groups_page.h"
#include "mobile_demo/ink_page.h"
#include "mobile_demo/inspector_page.h"
#include "mobile_demo/lists_page.h"
#include "mobile_demo/popups_page.h"
#include "mobile_demo/sheets_page.h"
#include "mobile_demo/smb_page.h"
#include "mobile_demo/tabs_page.h"
#include "mobile_demo/theme_page.h"
#include "mobile_demo/toasts_page.h"
#include "mobile_demo/zoom_page.h"

#include "luil/ui/badge_element.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/root_element.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/zoom_view_element.h"

#include "host/font_registry.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkTextBlob.h"
#include "include/core/SkTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
    // 데스크톱과 모바일의 접근성 설정에서 흔히 닿는 가장 큰 쪽의 글자 배율이다.
    constexpr float desktop_ratio { 2.25f };
    constexpr float mobile_ratio { 2.0f };

    // 시스템 글자 크기 표는 전역이다. test가 중간에 그만두어도 비운다.
    class system_font_scale
    {
    public:
        explicit system_font_scale(const float ratio)
        {
            REQUIRE(luil::set_system_font_sizes({ 0.0f, ratio }));
        }
        system_font_scale(const system_font_scale&) = delete;
        system_font_scale& operator=(const system_font_scale&) = delete;
        ~system_font_scale()
        {
            static_cast<void>(luil::set_system_font_sizes({}));
        }
    };

    // 그린 글 한 줄의 잉크와 그때의 자르는 자리다 (물리 픽셀).
    struct ink_run
    {
        SkRect ink {};
        SkIRect clip {};
        // 마지막 글자가 말줄임표다.
        bool ellipsis { false };
    };

    // 그린 글의 잉크 사각형을 모으는 canvas다. 글꼴의 줄 높이가 아니라 글자의 윤곽이 닿는 자리를 잰다.
    class ink_canvas final : public SkCanvas
    {
    public:
        explicit ink_canvas(const SkBitmap& bitmap)
            : SkCanvas { bitmap }
        {
        }

        [[nodiscard]] const std::vector<ink_run>& runs() const noexcept
        {
            return runs_;
        }

    protected:
        void onDrawTextBlob(const SkTextBlob* const blob, const SkScalar x, const SkScalar y, const SkPaint& paint) override
        {
            static_cast<void>(paint);
            const SkRect box { blob->bounds() };
            constexpr float step { 0.5f };
            float top { 0.0f };
            float bottom { 0.0f };
            bool found { false };
            for (float at { box.top() }; at < box.bottom(); at += step)
            {
                const SkScalar band[2] { at, at + step };
                if (blob->getIntercepts(band, nullptr) == 0)
                    continue;
                if (found == false)
                    top = at;
                found = true;
                bottom = at + step;
            }
            if (found == false)
                return;

            const SkScalar all[2] { top, bottom };
            std::vector<SkScalar> marks(static_cast<std::size_t>(blob->getIntercepts(all, nullptr)));
            blob->getIntercepts(all, marks.data());
            const auto [left, right] { std::minmax_element(marks.begin(), marks.end()) };
            const SkRect ink { getTotalMatrix().mapRect(SkRect::MakeLTRB(*left + x, top + y, *right + x, bottom + y)) };

            bool ellipsis { false };
            SkTextBlob::Iter iterator { *blob };
            SkTextBlob::Iter::Run run {};
            while (iterator.next(&run))
                if (run.fTypeface != nullptr && run.fGlyphCount > 0)
                    ellipsis = run.fGlyphIndices[run.fGlyphCount - 1] == run.fTypeface->unicharToGlyph(0x2026);
            runs_.push_back({ ink, getDeviceClipBounds(), ellipsis });
        }

    private:
        std::vector<ink_run> runs_ {};
    };

    // 그 점에 그려진 가장 안쪽의 element다.
    void deepest_at(const luil::ui_element& element, const float x, const float y, const luil::ui_element*& found)
    {
        if (element.visible() == false)
            return;
        const luil::rect_f box { element.bounds() };
        if (x >= box.x && x < box.x + box.width && y >= box.y && y < box.y + box.height)
            found = &element;
        else if (element.clip_children())
            return;
        for (const auto& child : element.children())
            deepest_at(*child, x, y, found);
    }

    [[nodiscard]] std::string narrow(const std::u8string_view text)
    {
        return { text.begin(), text.end() };
    }

    [[nodiscard]] std::string describe(const luil::ui_element* const element)
    {
        if (element == nullptr)
            return "?";
        const luil::rect_f box { element->bounds() };
        return "kind " + std::to_string(static_cast<unsigned>(element->id().kind)) + " '" + narrow(element->id().owner) + "' \"" + narrow(element->accessibility().name).substr(0, 90) + "\" y "
            + std::to_string(static_cast<int>(box.y)) + " h " + std::to_string(static_cast<int>(box.height));
    }

    [[nodiscard]] std::vector<ink_run> drawn_text(const luil::ui_tree& tree, const int width, const int height)
    {
        const sk_sp<SkTypeface> face { luil::configured_ui_typeface() };
        const luil::ui_style& style { tree.style() != nullptr ? *tree.style() : luil::default_ui_style() };
        const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
        // 폭이 없는 canvas에 바로 그리면 밖의 글이 버려진다. 그림으로 담아 같은 크기의 canvas에 되돌린다.
        SkPictureRecorder recorder {};
        SkCanvas* const canvas { recorder.beginRecording(SkRect::MakeIWH(width, height)) };
        luil::draw_context context {
            .canvas = *canvas,
            .codicon_typeface = nullptr,
            .ui_typeface = face.get(),
            .code_typeface = face.get(),
            .palette = palette,
            .scale = 1.0f,
            .now = std::chrono::steady_clock::time_point {},
            .metrics = style.metrics,
            .reduce_motion = true,
            .theme = luil::color_theme::light,
        };
        tree.draw(context, {});
        const sk_sp<SkPicture> picture { recorder.finishRecordingAsPicture() };
        SkBitmap bitmap {};
        REQUIRE(bitmap.tryAllocN32Pixels(width, height));
        ink_canvas probe { bitmap };
        picture->playback(&probe);
        return probe.runs();
    }

    // 폭에서 끝을 줄여도 되는 글이다. 이름과 값, 단추의 글처럼 낱말로 읽는 것이고 owner의 앞부분으로 적는다.
    using word_owners = std::vector<std::u8string_view>;

    // 잘리거나 겹친 글과, 줄어든 문장이다. 비어 있어야 한다.
    //  - 스크롤되는 창의 가장자리에 걸린 행은 원래 잘린다. 그래서 자르는 자리가 아니라 **그 글을 그린 element의 상자**와 견준다.
    //    상자를 넘지 않는 글은 상자가 다 보이는 동안 잘리지 않는다.
    [[nodiscard]] std::vector<std::string> text_faults(const luil::ui_tree& tree, const int width, const int height, const word_owners& words)
    {
        std::vector<std::string> faults {};
        const std::vector<ink_run> runs { drawn_text(tree, width, height) };
        CHECK(runs.empty() == false);
        const auto owner_of = [&tree](const SkRect& ink) {
            const luil::ui_element* found { nullptr };
            deepest_at(*tree.root(), ink.centerX(), ink.centerY(), found);
            return found;
        };
        for (std::size_t index { 0 }; index < runs.size(); ++index)
        {
            const ink_run& run { runs[index] };
            SkRect shown { run.ink };
            if (shown.intersect(SkRect::Make(run.clip)) == false)
                continue;
            // canvas는 자르는 자리를 바깥쪽 정수로 넓혀 답한다. 흘리는 창의 끝에 걸린 행의 1px이 안 되는 조각은 화면에 없고,
            // 그 자리는 이미 창 아래의 막대다. 그 행의 글을 막대가 그린 것으로 세지 않는다.
            if (shown.height() < 1.0f && shown.height() < run.ink.height())
                continue;
            const luil::ui_element* const owner { owner_of(shown) };
            if (owner != nullptr)
            {
                const luil::rect_f box { owner->bounds() };
                const float above { box.y - run.ink.top() };
                const float below { run.ink.bottom() - (box.y + box.height) };
                if (above > 1.0f || below > 1.0f)
                    faults.push_back("outside its box by " + std::to_string(std::max(above, below)) + ": " + describe(owner));

                const std::u8string name { owner->accessibility().name };
                const luil::access_role role { owner->accessibility().role };
                const bool label { role == luil::access_role::static_text || role == luil::access_role::heading };
                if (label && run.ink.right() > box.x + box.width + 1.0f)
                    faults.push_back("past the right edge by " + std::to_string(run.ink.right() - (box.x + box.width)) + ": " + describe(owner));
                const bool word { std::ranges::any_of(words, [owner](const std::u8string_view prefix) { return owner->id().owner.starts_with(prefix); }) };
                // 정보 막대는 제목과 본문을 직접 그린다.
                const bool sentence { label || owner->id().kind == luil::ui_element_kind::info_bar };
                if (run.ellipsis && sentence && word == false && name.ends_with(u8"…") == false)
                    faults.push_back("sentence cut at the width: " + describe(owner));
                // 색 고르기의 16진 칸은 값을 끝까지 보인다. 다른 입력 칸의 긴 글은 칸 안에서 흐른다.
                const bool hex { owner->id().owner.ends_with(u8"color-hex") };
                if (hex && run.ink.right() > static_cast<float>(run.clip.right()) + 1.0f)
                    faults.push_back("value cut by " + std::to_string(run.ink.right() - static_cast<float>(run.clip.right())) + ": " + describe(owner));
            }
            for (std::size_t other { index + 1 }; other < runs.size(); ++other)
            {
                SkRect against { runs[other].ink };
                SkRect common { shown };
                if (against.intersect(SkRect::Make(runs[other].clip)) == false || common.intersect(against) == false)
                    continue;
                // 여러 줄 칸은 링크를 바탕 글 위에 같은 자리로 한 번 더 그린다.
                if (run.ink == runs[other].ink)
                    continue;
                if (common.height() >= 1.5f && common.width() >= 3.0f)
                    faults.push_back("over each other: " + describe(owner) + " and " + describe(owner_of(against)));
            }
        }
        return faults;
    }

    void check_faults(const luil::ui_tree& tree, const int width, const int height, const word_owners& words)
    {
        for (const std::string& fault : text_faults(tree, width, height, words))
            FAIL_CHECK(fault);
    }

    // 페이지를 그 크기에 놓고 글을 본다. `page`는 tree보다 오래 산다. `style`이 비면 내장 스타일이다.
    void check_text(const std::string& name, std::unique_ptr<luil::ui_element> page, const float width, const float height, const word_owners& words
        , const std::shared_ptr<const luil::ui_style>& style = {})
    {
        const std::string page_name { name + " " + std::to_string(static_cast<int>(width)) + "x" + std::to_string(static_cast<int>(height)) };
        CAPTURE(page_name);
        const luil::ui_tree tree { luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, width, height }, 1.0f, {}, style) };
        check_faults(tree, static_cast<int>(width), static_cast<int>(height), words);
    }

    // 창의 자리를 나눠 갖는 데스크톱 페이지다. 사이드바를 뺀 폭 둘에서 본다.
    template <typename Page>
    void check_desktop_page(const std::string& name, Page& page, const word_owners& words = {}, const float height = 900.0f, const std::shared_ptr<const luil::ui_style>& style = {})
    {
        for (const float width : { 1000.0f, 840.0f })
            check_text(name, page.build(width, height, 1.0f), width, height, words, style);
    }

    // 고른 모양 세트로 짓고 배치한 페이지다. 셸처럼 짓기 전에 스타일을 넘긴다.
    template <typename Page>
    void check_styled_page(const std::string& name, Page& page, const std::shared_ptr<const luil::ui_style>& style, const float height = 900.0f)
    {
        page.set_app_style(style);
        check_desktop_page(name, page, {}, height, style);
    }

    // 흘리는 모바일 페이지다. 내용의 높이만큼의 화면에 통째로 놓는다.
    template <typename Build>
    void check_mobile_content(const std::string& name, const Build& build, const word_owners& words = {})
    {
        for (const float width : { 400.0f, 360.0f })
        {
            mobile_demo::page_content content { build(width) };
            const float height { std::ceil(content.height) };
            check_text(name, std::move(content.element), width, height, words);
        }
    }

    template <typename Message, typename Page>
    void deliver(Page& page, Message message)
    {
        REQUIRE(page.handle(luil::app_message { std::move(message) }));
    }

    [[nodiscard]] float height_of(const luil::ui_tree& tree, const luil::ui_element_id& id)
    {
        const luil::ui_element* const found { tree.find(id) };
        CAPTURE(narrow(id.owner));
        REQUIRE(found != nullptr);
        return found->bounds().height;
    }

    // 흘리는 데스크톱 페이지는 내용이 다 보이는 높이로 본다.
    constexpr float whole_page { 6000.0f };
}

TEST_CASE("The scrolling pages of the desktop demo keep their text whole at a large system text size", "[demo][font-scale][native]")
{
    const system_font_scale scale { desktop_ratio };
    // 미리 보기 카드와 색 이름은 이름이다. 값 줄은 한 줄로 둔다.
    demo::gallery_page gallery {};
    for (const float width : { 1000.0f, 840.0f })
    {
        check_text("overview", gallery.build_overview(width), width, whole_page, {});
        check_text("controls", gallery.build_controls(width, 1.0f), width, whole_page, { u8"gallery/wrapped-description" });
    }
    demo::basics_page basics {};
    check_desktop_page("basics", basics, {}, whole_page);
    demo::popups_page popups {};
    check_desktop_page("popups", popups, {}, whole_page);
    // 미리 보기는 마크다운으로 그린다.
    deliver(popups, demo::card_menu_select_intent { u8"열기" });
    check_desktop_page("popups/preview", popups, {}, whole_page);
    demo::rich_text_page rich_text {};
    check_desktop_page("rich-text", rich_text, {}, whole_page);
    demo::theme_page theme {};
    check_desktop_page("theme", theme, {}, whole_page);
    demo::toasts_page toasts {};
    check_desktop_page("toasts", toasts, {}, whole_page);
    demo::windows_page windows {};
    check_desktop_page("windows", windows, {}, whole_page);
}

TEST_CASE("The desktop demo pages that share the window keep their text whole at a large system text size", "[demo][font-scale][native]")
{
    const system_font_scale scale { desktop_ratio };
    demo::files_page files {};
    check_desktop_page("files", files);
    demo::groups_page groups {};
    check_desktop_page("groups", groups);
    demo::images_page images {};
    check_desktop_page("images", images);
    demo::ink_page ink {};
    check_desktop_page("ink", ink);
    demo::inspector_page inspector {};
    check_desktop_page("inspector", inspector);
    // 가상 목록의 번호와 걸린 시간은 행 안의 값이다.
    demo::lists_page lists {};
    check_desktop_page("lists", lists, { u8"log-index-", u8"log-elapsed-", u8"log-label-" });
    demo::network_page network {};
    network.set_base_url(u8"http://127.0.0.1:8123");
    check_desktop_page("network", network);
    demo::tabs_page tabs {};
    check_desktop_page("tabs", tabs);
    demo::webview_page webview {};
    webview.set_base_url(u8"http://127.0.0.1:8123");
    check_desktop_page("webview", webview);
    demo::workbench_page workbench {};
    check_desktop_page("workbench", workbench);
    demo::zoom_page zoom {};
    check_desktop_page("zoom", zoom);
}

TEST_CASE("The desktop demo pages keep their text whole in every shape style", "[demo][font-scale][style][native]")
{
    for (const float ratio : { 1.0f, desktop_ratio })
    {
        CAPTURE(ratio);
        const system_font_scale scale { ratio };
        for (const luil::style_preset_info& shape : luil::shape_styles())
        {
            const std::string shape_name { narrow(shape.id) };
            CAPTURE(shape_name);
            const std::shared_ptr<const luil::ui_style> style { luil::style_preset(u8"default", shape.id) };
            REQUIRE(style != nullptr);
            demo::toasts_page toasts {};
            check_styled_page("toasts", toasts, style, whole_page);
            demo::webview_page webview {};
            webview.set_base_url(u8"http://127.0.0.1:8123");
            check_styled_page("webview", webview, style);
            // 작업대는 창에 다 들지 않으면 흘린다. 흘리는 창과 다 보이는 창에서 함께 본다.
            demo::workbench_page workbench {};
            for (const float height : { 900.0f, 600.0f, 1600.0f })
                check_styled_page("workbench", workbench, style, height);
        }
    }
}

TEST_CASE("The desktop demo pages keep their places at the default text size and the built-in style", "[demo][font-scale][style][native]")
{
    const auto slot_of = [](const luil::ui_tree& tree, const luil::ui_element_id& id) {
        const luil::ui_element* const found { tree.find(id) };
        CAPTURE(narrow(id.owner));
        REQUIRE(found != nullptr);
        return found->bounds();
    };
    const luil::rect_f window { 0.0f, 0.0f, 1000.0f, 900.0f };

    demo::webview_page webview {};
    webview.set_base_url(u8"http://127.0.0.1:8123");
    const luil::ui_tree webview_tree { luil::make_arranged_tree(webview.build(window.width, window.height, 1.0f), window, 1.0f) };
    CHECK(slot_of(webview_tree, { luil::ui_element_kind::tab_bar, u8"webview" }) == luil::rect_f { 40.0f, 100.0f, 920.0f, 34.0f });

    // 정보 막대는 스타일 없이 잰 높이로 서고 8을 띄운다.
    demo::toasts_page toasts {};
    const luil::ui_tree toasts_tree { luil::make_arranged_tree(toasts.build(window.width, whole_page, 1.0f), { 0.0f, 0.0f, window.width, whole_page }, 1.0f) };
    float next { 0.0f };
    for (const std::u8string_view severity : { u8"info", u8"success", u8"warning", u8"error" })
    {
        const luil::ui_element* const bar { toasts_tree.find({ luil::ui_element_kind::info_bar, std::u8string { severity } }) };
        REQUIRE(bar != nullptr);
        const luil::rect_f box { bar->bounds() };
        CHECK(box.width == 688.0f);
        CHECK(box.height == bar->preferred_size(luil::measure_context { .scale = 1.0f }, box.width).value_or(luil::size_f {}).height);
        if (next > 0.0f)
            CHECK(box.y == next);
        next = box.y + box.height + 8.0f;
    }

    demo::workbench_page workbench {};
    const luil::ui_tree workbench_tree { luil::make_arranged_tree(workbench.build(window.width, window.height, 1.0f), window, 1.0f) };
    const auto part_of = [&](const std::u8string_view owner) {
        return slot_of(workbench_tree, { demo::kind_workbench, std::u8string { owner } });
    };
    CHECK(workbench_tree.find({ luil::ui_element_kind::scroll_area, u8"workbench-page" }) == nullptr);
    CHECK(part_of(u8"root") == window);
    CHECK(part_of(u8"header-block") == luil::rect_f { 40.0f, 32.0f, 920.0f, 48.0f });
    CHECK(part_of(u8"history-bar") == luil::rect_f { 40.0f, 92.0f, 920.0f, 28.0f });
    CHECK(part_of(u8"body") == luil::rect_f { 40.0f, 132.0f, 920.0f, 628.0f });
    CHECK(part_of(u8"changes-panel") == luil::rect_f { 279.0f, 132.0f, 681.0f, 308.0f });
    CHECK(part_of(u8"diff-panel") == luil::rect_f { 279.0f, 452.0f, 681.0f, 308.0f });
    CHECK(part_of(u8"form") == luil::rect_f { 40.0f, 772.0f, 920.0f, 96.0f });
    // 배지는 단추의 오른쪽 위 모서리에서 8씩 나간다.
    const luil::rect_f commit { part_of(u8"commit") };
    const luil::rect_f badge { part_of(u8"commit-count") };
    CHECK(badge.y == commit.y - 8.0f);
    CHECK(badge.x + badge.width == commit.x + commit.width + 8.0f);
}

TEST_CASE("The pages of the mobile demo keep their text whole at a large system text size", "[mobile-demo][font-scale][native]")
{
    const system_font_scale scale { mobile_ratio };
    mobile_demo::basics_page basics {};
    check_mobile_content("basics", [&basics](const float width) { return basics.build(width, 1.0f); });
    mobile_demo::device_page device {};
    check_mobile_content("device", [&device](const float width) { return device.build(width, 1.0f, { .width = width, .height = 800.0f }); });
    mobile_demo::files_page files {};
    check_mobile_content("files", [&files](const float width) { return files.build(width, 1.0f); });
    mobile_demo::groups_page groups {};
    check_mobile_content("groups", [&groups](const float width) { return groups.build(width, 1.0f); });
    mobile_demo::inspector_page inspector {};
    check_mobile_content("inspector", [&inspector](const float width) { return inspector.build(width, 1.0f); });
    mobile_demo::popups_page popups {};
    check_mobile_content("popups", [&popups](const float width) { return popups.build(width, 1.0f); });
    mobile_demo::sheets_page sheets {};
    check_mobile_content("sheets", [&sheets](const float width) { return sheets.build(width, 1.0f); });
    mobile_demo::smb_page smb {};
    check_mobile_content("smb", [&smb](const float width) { return smb.build(width, 1.0f); });
    mobile_demo::theme_page theme {};
    check_mobile_content("theme", [&theme](const float width) { return theme.build(width, 1.0f); });
    mobile_demo::toasts_page toasts {};
    check_mobile_content("toasts", [&toasts](const float width) { return toasts.build(width, 1.0f); });

    for (const float width : { 400.0f, 360.0f })
    {
        constexpr float height { 1000.0f };
        mobile_demo::ink_page ink {};
        check_text("ink", ink.build(width, height, 1.0f), width, height, {});
        mobile_demo::tabs_page tabs {};
        check_text("tabs", tabs.build(width, height, 1.0f), width, height, {});
        mobile_demo::zoom_page zoom {};
        check_text("zoom", zoom.build(width, height, 1.0f), width, height, {});
        for (const std::u8string_view view : { u8"list", u8"tree", u8"log" })
        {
            mobile_demo::lists_page lists {};
            deliver(lists, mobile_demo::list_view_intent { std::u8string { view } });
            check_text("lists/" + narrow(view), lists.build(width, height, 1.0f), width, height, { u8"log-index-", u8"log-elapsed-", u8"log-label-" });
        }

        // 시트의 머리와 목록이다.
        deliver(sheets, mobile_demo::sheet_open_intent { luil::sheet_kind::bottom, true });
        auto root { std::make_unique<luil::root_element>() };
        const luil::rect_f slot { 0.0f, 0.0f, width, height };
        root->arrange({ .slot = slot });
        sheets.add_overlay(*root, width, height, 1.0f, slot, std::chrono::steady_clock::now(), {});
        const luil::ui_tree tree { std::move(root) };
        CAPTURE(width);
        check_faults(tree, static_cast<int>(width), static_cast<int>(height), {});
    }
}

TEST_CASE("The toasts of the desktop demo keep their text whole at a large system text size", "[demo][font-scale][native]")
{
    const system_font_scale scale { desktop_ratio };
    demo::toasts_page toasts {};
    deliver(toasts, demo::toast_request_intent { u8"저장 공간이 얼마 남지 않았다.", luil::toast_severity::warning });
    deliver(toasts, demo::toast_request_intent { u8"항목을 지웠다.", luil::toast_severity::info, std::chrono::milliseconds { 0 } });
    static_cast<void>(toasts.build(1000.0f, 900.0f, 1.0f));
    check_text("toast overlay", toasts.make_overlay(), 1200.0f, 900.0f, {});
}

namespace {
    // element 하나를 바라는 크기로 놓은 tree다. 크기를 답하지 않는 축은 `otherwise`다.
    [[nodiscard]] luil::ui_tree fitted_tree(std::unique_ptr<luil::ui_element> element, const luil::size_f otherwise, const float available_width = std::numeric_limits<float>::infinity())
    {
        const luil::size_f size { element->preferred_size(luil::measure_context { .scale = 1.0f }, available_width).value_or(otherwise) };
        return luil::make_arranged_tree(std::move(element), { 0.0f, 0.0f, size.width, size.height }, 1.0f);
    }

    [[nodiscard]] std::vector<ink_run> drawn_text(const luil::ui_tree& tree)
    {
        const luil::rect_f box { tree.root()->bounds() };
        return drawn_text(tree, static_cast<int>(std::ceil(box.width)), static_cast<int>(std::ceil(box.height)));
    }

    [[nodiscard]] std::unique_ptr<luil::ui_element> make_zoom_controls(const float zoom)
    {
        luil::zoom_controls_config config {};
        config.view.owner = u8"plan";
        config.view.zoom = zoom;
        config.view.minimum_zoom = 0.1f;
        config.view.maximum_zoom = 64.0f;
        config.view.content_bounds = luil::rect_f { 0.0f, 0.0f, 400.0f, 200.0f };
        config.view.zoom_by = [](const float, const luil::zoom_point) { return luil::make_app_action(0); };
        config.view.pan_by = [](const luil::zoom_point) { return luil::make_app_action(0); };
        config.decrease_label = u8"Out";
        config.increase_label = u8"In";
        config.fit_label = u8"Fit";
        return std::make_unique<luil::zoom_controls_element>(std::move(config));
    }

    [[nodiscard]] std::vector<float> child_widths(const luil::ui_tree& tree)
    {
        std::vector<float> widths {};
        for (const auto& child : tree.root()->children())
            widths.push_back(child->bounds().width);
        return widths;
    }

    const luil::ui_element_id hex_id { demo::kind_gallery_color_hex_input, u8"hex" };

    [[nodiscard]] luil::color_picker_config make_color_picker(const std::u8string& hex)
    {
        luil::color_picker_config config {};
        config.owner = u8"color";
        config.alpha = true;
        config.change_to = [](const luil::hsv_color value) { return luil::make_app_action(value); };
        config.hex = luil::color_picker_hex { .id = hex_id, .value = { .text = hex } };
        return config;
    }

    // 큰 배율에서 색 고르기의 16진 글이 칸 오른쪽 끝을 넘은 만큼이다. 0 이하면 값이 다 보인다.
    [[nodiscard]] float hex_cut(const std::u8string& hex)
    {
        const luil::color_picker_config config { make_color_picker(hex) };
        const luil::size_f size { luil::color_picker_element::size_for(config) };
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::color_picker_element>(config), { 0.0f, 0.0f, size.width, size.height }, 1.0f) };
        const std::vector<ink_run> runs { drawn_text(tree) };
        REQUIRE(runs.size() == 1);
        return runs.front().ink.right() - static_cast<float>(runs.front().clip.right());
    }

    [[nodiscard]] luil::info_bar_config make_titled_bar()
    {
        luil::info_bar_config config {};
        config.owner = u8"bar";
        config.title = u8"The connection to the server was lost";
        config.message = u8"Check the cable.";
        config.close = luil::make_message_action(0);
        return config;
    }
}

TEST_CASE("The zoom controls show the whole percent and button text at every text size", "[zoom][font-scale][native]")
{
    // 글자 크기 1배에서는 값이 무엇이든 정해 둔 폭이다.
    const std::vector<float> usual { 56.0f, 64.0f, 56.0f, 56.0f };
    CHECK(child_widths(fitted_tree(make_zoom_controls(1.0f), { 244.0f, 28.0f })) == usual);
    CHECK(child_widths(fitted_tree(make_zoom_controls(64.0f), { 244.0f, 28.0f })) == usual);

    for (const float ratio : { 1.0f, 1.5f, 2.0f, 2.25f })
    {
        CAPTURE(ratio);
        const system_font_scale scale { ratio };
        std::vector<float> widths {};
        for (const float zoom : { 0.1f, 1.0f, 8.88f, 64.0f })
        {
            CAPTURE(zoom);
            const luil::ui_tree tree { fitted_tree(make_zoom_controls(zoom), { 244.0f, 28.0f }) };
            const std::vector<ink_run> runs { drawn_text(tree) };
            CHECK(runs.size() == 4);
            CHECK(std::ranges::none_of(runs, &ink_run::ellipsis));
            check_faults(tree, static_cast<int>(std::ceil(tree.root()->bounds().width)), static_cast<int>(std::ceil(tree.root()->bounds().height)), {});
            // 배율이 바뀌어도 단추의 자리는 그대로다.
            if (widths.empty())
                widths = child_widths(tree);
            CHECK(child_widths(tree) == widths);
        }

        // 글자 크기 1배의 폭만 받은 줄에서도 값은 줄지 않는다. 단추가 자리를 내준다.
        const luil::ui_tree tight { luil::make_arranged_tree(make_zoom_controls(64.0f), { 0.0f, 0.0f, 244.0f, 64.0f }, 1.0f) };
        const luil::ui_element* const value { tight.find({ luil::ui_element_kind::zoom_label, u8"plan" }) };
        REQUIRE(value != nullptr);
        for (const ink_run& run : drawn_text(tight))
            if (value->bounds().x <= run.ink.centerX() && run.ink.centerX() < value->bounds().x + value->bounds().width)
                CHECK_FALSE(run.ellipsis);
        const luil::rect_f last { tight.root()->children().back()->bounds() };
        CHECK(last.x + last.width <= 244.01f);
    }
}

TEST_CASE("A badge pill holds its text at every text size", "[ui][badge][font-scale][native]")
{
    const auto make_badge = [](const std::u8string& text, const luil::badge_tone tone) {
        return std::make_unique<luil::badge_element>(luil::ui_element_id { demo::kind_text, u8"badge" }, luil::badge_config { .text = text, .tone = tone });
    };
    CHECK(fitted_tree(make_badge(u8"128", luil::badge_tone::accent), {}).root()->bounds().height == 18.0f);

    for (const float ratio : { 1.0f, 1.5f, 2.0f, 2.25f })
    {
        CAPTURE(ratio);
        const system_font_scale scale { ratio };
        for (const std::u8string_view text : { u8"8", u8"128", u8"Agj|" })
            for (const luil::badge_tone tone : { luil::badge_tone::accent, luil::badge_tone::neutral, luil::badge_tone::warning })
            {
                const luil::ui_tree tree { fitted_tree(make_badge(std::u8string { text }, tone), {}) };
                const luil::rect_f box { tree.root()->bounds() };
                const std::vector<ink_run> runs { drawn_text(tree) };
                CAPTURE(narrow(text), box.width, box.height);
                REQUIRE(runs.size() == 1);
                const SkRect ink { runs.front().ink };
                CAPTURE(ink.left(), ink.top(), ink.right(), ink.bottom());
                CHECK_FALSE(runs.front().ellipsis);
                CHECK(ink.top() >= 0.0f);
                CHECK(ink.bottom() <= box.height);
                CHECK(ink.left() >= 0.0f);
                CHECK(ink.right() <= box.width);
            }
    }
}

TEST_CASE("The hex field of a color picker shows the longest value at every text size", "[ui][color-picker][font-scale][native]")
{
    CHECK(luil::color_picker_element::size_for(make_color_picker(u8"#FF8800CC")).width == luil::color_picker_plane_size);

    for (const float ratio : { 1.0f, 1.5f, 2.0f, 2.25f })
    {
        CAPTURE(ratio);
        const system_font_scale scale { ratio };
        // 자리마다 다른 글자와, 폭이 넓은 글자만 든 값이다.
        for (const std::u8string_view hex : { u8"#FF8800CC", u8"#80FF8040", u8"#DDDDDDDD", u8"#AAAAAAAA", u8"#00000000" })
        {
            CAPTURE(narrow(hex));
            CHECK(hex_cut(std::u8string { hex }) <= 0.0f);
        }
    }
}

TEST_CASE("An info bar title breaks its line instead of ending early at every text size", "[ui][info-bar][font-scale][native]")
{
    for (const float ratio : { 1.0f, 1.5f, 2.0f, 2.25f })
    {
        CAPTURE(ratio);
        const system_font_scale scale { ratio };
        for (const float width : { 640.0f, 320.0f, 220.0f })
        {
            CAPTURE(width);
            const luil::ui_tree tree { fitted_tree(std::make_unique<luil::info_bar_element>(make_titled_bar()), {}, width) };
            const luil::rect_f box { tree.root()->bounds() };
            CHECK(std::ranges::none_of(drawn_text(tree), &ink_run::ellipsis));
            check_faults(tree, static_cast<int>(std::ceil(box.width)), static_cast<int>(std::ceil(box.height)), {});
        }
    }
}

TEST_CASE("The text fields of the demos keep their heights at the default text size and grow with it", "[demo][mobile-demo][font-scale][native]")
{
    // 칸의 높이는 보이는 줄 수를 지킨다. 글자 크기 1배에서는 정해 둔 높이 그대로다.
    struct field_heights
    {
        float memo { 0.0f };
        float link_view { 0.0f };
        float code { 0.0f };
        float preview { 0.0f };
        float touch_memo { 0.0f };
        float touch_code { 0.0f };
        float touch_editor { 0.0f };
        float menu_bar { 0.0f };
    };
    const auto measure_fields = [] {
        field_heights heights {};
        demo::basics_page basics {};
        const luil::ui_tree basics_tree { luil::make_arranged_tree(basics.build(1000.0f, whole_page, 1.0f), { 0.0f, 0.0f, 1000.0f, whole_page }, 1.0f) };
        heights.memo = height_of(basics_tree, { demo::kind_memo_input });
        heights.link_view = height_of(basics_tree, { demo::kind_link_view_input });
        heights.code = height_of(basics_tree, { demo::kind_code_input });

        demo::popups_page popups {};
        deliver(popups, demo::card_menu_select_intent { u8"열기" });
        const luil::ui_tree popups_tree { luil::make_arranged_tree(popups.build(1000.0f, whole_page, 1.0f), { 0.0f, 0.0f, 1000.0f, whole_page }, 1.0f) };
        heights.preview = height_of(popups_tree, { demo::kind_text, u8"document-preview" });

        mobile_demo::basics_page touch {};
        mobile_demo::page_content content { touch.build(400.0f, 1.0f) };
        const float height { content.height };
        const luil::ui_tree touch_tree { luil::make_arranged_tree(std::move(content.element), { 0.0f, 0.0f, 400.0f, height }, 1.0f) };
        heights.touch_memo = height_of(touch_tree, { mobile_demo::kind_memo_input });
        heights.touch_code = height_of(touch_tree, { mobile_demo::kind_code_input });
        heights.touch_editor = height_of(touch_tree, { mobile_demo::kind_rich_editor_input, u8"rich-editor" });

        const demo::shell_menu menu {};
        heights.menu_bar = menu.make_bar()->preferred_size(luil::measure_context { .scale = 1.0f }, 1000.0f).value_or(luil::size_f {}).height;
        return heights;
    };

    const field_heights usual { measure_fields() };
    CHECK(usual.memo == 96.0f);
    CHECK(usual.link_view == 44.0f);
    CHECK(usual.code == 160.0f);
    CHECK(usual.preview == 180.0f);
    CHECK(usual.touch_memo == 96.0f);
    CHECK(usual.touch_code == 160.0f);
    CHECK(usual.touch_editor == 140.0f);
    CHECK(usual.menu_bar == luil::menu_bar_height);

    const system_font_scale scale { mobile_ratio };
    const field_heights large { measure_fields() };
    CHECK(large.memo > usual.memo);
    CHECK(large.link_view > usual.link_view);
    CHECK(large.code > usual.code);
    CHECK(large.preview > usual.preview);
    CHECK(large.touch_memo > usual.touch_memo);
    CHECK(large.touch_code > usual.touch_code);
    CHECK(large.touch_editor > usual.touch_editor);
    CHECK(large.menu_bar > usual.menu_bar);
}

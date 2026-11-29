// 설명서 카드의 컴포넌트 미리보기 그림을 뽑는다.
//
// 카드마다 element 하나를 지어 밝게·어둡게 두 테마로 창·GPU 없이 그리고
// `<출력 폴더>/<id>-light.png`, `<id>-dark.png`로 쓴다. 그림은 언제나 640×360 픽셀이다.
//  - 그리기는 tests/raster_probe.cpp와 src/host/frame_state.cpp의 draw_frame·draw_overlay가 하는 일을 옮긴 것이다.
//    raster_probe는 codicon 글꼴을 싣지 않고 비트맵을 내주지 않아 직접 그린다.

#include "preview.h"

#include "host/font_registry.h"
#include "luil/text/fonts.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/image_encode.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/ui_image.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/core/SkString.h"
#include "include/core/SkTypeface.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string_view>

namespace preview {
    namespace {
        board current {};
    }

    const board& current_board() noexcept
    {
        return current;
    }

    luil::ui_element_id make_id(const std::uint32_t index, std::u8string owner)
    {
        return luil::ui_element_id { luil::application_element_kind(index), std::move(owner) };
    }

    luil::input_action no_message()
    {
        return luil::make_app_action(preview_intent {});
    }

    luil::ui_action no_action()
    {
        return luil::make_message_action(preview_intent {});
    }

    std::unique_ptr<luil::ui_element> centered_box(std::unique_ptr<luil::ui_element> child, const float width, const float height)
    {
        luil::stack_config column_config {};
        column_config.main_alignment = luil::stack_main_alignment::center;
        column_config.cross_alignment = luil::stack_alignment::center;
        auto column { std::make_unique<luil::stack_element>(make_id(902, u8"box"), column_config) };
        if (height > 0.0f)
            column->add(std::move(child), { .length = height, .cross_length = width });
        else
            column->add(std::move(child), { .cross_length = width, .fit = true });
        return column;
    }

    std::unique_ptr<luil::ui_element> centered_row(std::vector<std::unique_ptr<luil::ui_element>> children, const float row_height, const float spacing)
    {
        luil::stack_config row_config {};
        row_config.direction = luil::stack_direction::row;
        row_config.spacing = spacing;
        row_config.main_alignment = luil::stack_main_alignment::center;
        row_config.cross_alignment = luil::stack_alignment::center;
        auto row { std::make_unique<luil::stack_element>(make_id(900, u8"row"), row_config) };
        for (auto& child : children)
            row->add_fit(std::move(child));

        luil::stack_config column_config {};
        column_config.main_alignment = luil::stack_main_alignment::center;
        auto column { std::make_unique<luil::stack_element>(make_id(901, u8"column"), column_config) };
        column->add(std::move(row), row_height);
        return column;
    }

    std::unique_ptr<luil::ui_element> centered_column(std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows, const float width, const float spacing)
    {
        luil::stack_config column_config {};
        column_config.spacing = spacing;
        column_config.main_alignment = luil::stack_main_alignment::center;
        column_config.cross_alignment = luil::stack_alignment::center;
        auto column { std::make_unique<luil::stack_element>(make_id(903, u8"rows"), column_config) };
        for (auto& [child, height] : rows)
            column->add(std::move(child), { .length = height, .cross_length = width });
        return column;
    }

    std::unique_ptr<luil::ui_element> padded(std::unique_ptr<luil::ui_element> child, const float padding)
    {
        luil::stack_config config {};
        config.padding = luil::edge_insets::all(padding);
        auto column { std::make_unique<luil::stack_element>(make_id(904, u8"padded"), config) };
        column->add_flexible(std::move(child));
        return column;
    }

    std::unique_ptr<luil::ui_element> make_label(std::u8string text, const float size, const luil::label_color_role role, const luil::font_weight weight)
    {
        luil::label_config config {};
        config.text = std::move(text);
        config.font_size = size;
        config.color = role;
        config.weight = weight;
        static std::uint32_t serial { 0 };
        return std::make_unique<luil::label_element>(make_id(905, u8"label-" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(++serial).c_str()))), std::move(config));
    }

    std::unique_ptr<luil::ui_element> make_swatch(std::u8string text)
    {
        luil::panel_config config {};
        config.background = [](const luil::ui_color_palette& palette) { return palette.soft_button_background; };
        config.border = [](const luil::ui_color_palette& palette) { return palette.accent; };
        config.corner_radius = 4.0f;
        static std::uint32_t serial { 0 };
        auto panel { std::make_unique<luil::panel_element>(make_id(906, u8"swatch-" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(++serial).c_str()))), std::move(config)) };
        luil::label_config label {};
        label.text = std::move(text);
        label.font_size = 11.0f;
        label.color = luil::label_color_role::primary;
        label.align = luil::text_align::center;
        // 가운데 줄에 글을 세운다 (판이 세로로 늘어도 글은 가운데다).
        luil::stack_config center {};
        center.main_alignment = luil::stack_main_alignment::center;
        auto column { std::make_unique<luil::stack_element>(make_id(907, u8"swatch-column-" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(serial).c_str()))), center) };
        column->add(std::make_unique<luil::label_element>(make_id(908, u8"swatch-label-" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(serial).c_str()))), std::move(label)), 16.0f);
        panel->set_content(std::move(column));
        return panel;
    }

    std::unique_ptr<luil::ui_element> make_backdrop_page()
    {
        luil::stack_config config {};
        config.spacing = 6.0f;
        config.padding = luil::edge_insets::all(16.0f);
        auto column { std::make_unique<luil::stack_element>(make_id(909, u8"backdrop"), config) };
        column->add(make_label(u8"문서", 15.0f, luil::label_color_role::primary, luil::font_weight::semibold), 22.0f);
        for (const char8_t* line : { u8"분기 보고서.md", u8"회의록 — 11월", u8"README.md", u8"설계 메모" })
            column->add(make_label(line, 12.0f, luil::label_color_role::dim), 20.0f);
        return column;
    }

    std::u8string repository_path(const std::u8string_view relative)
    {
        return std::u8string { reinterpret_cast<const char8_t*>(LUIL_PREVIEW_REPOSITORY) } + u8"/" + std::u8string { relative };
    }
}

namespace {
    // 가족 이름 → typeface와 글자 → 대체 typeface다. macOS host(src/macos/macos_app.mm의 registry_font_resolver)와 같다.
    //  - 대체를 걸지 않으면 SF에 없는 한글이 .notdef로 그려진다.
    struct registry_font_resolver final : luil::font_resolver, luil::font_fallback
    {
        [[nodiscard]] SkTypeface* family(const std::u8string_view name) const override
        {
            return luil::family_typeface(name).get();
        }

        [[nodiscard]] sk_sp<SkTypeface> for_codepoint(const char32_t codepoint) const override
        {
            return luil::fallback_typeface(codepoint);
        }

        [[nodiscard]] sk_sp<SkTypeface> for_styled_codepoint(const char32_t codepoint, const luil::font_style style) const override
        {
            return luil::fallback_typeface(codepoint, style);
        }
    };

    struct fonts
    {
        sk_sp<SkTypeface> ui {};
        sk_sp<SkTypeface> code {};
        sk_sp<SkTypeface> codicon {};
        const registry_font_resolver* resolver { nullptr };
    };

    // popup 하나를 주 tree 위에 겹쳐 그린다. src/host/frame_state.cpp의 draw_overlay와 같다 (모바일 host의 겹침):
    // 아래로 번지는 그림자, 창 바탕, tree, 1px 테두리다. 데스크톱은 popup이 자기 창이라 그림자를 OS가 그린다.
    void draw_popup(SkCanvas& canvas, luil::draw_context& context, const luil::ui_popup& popup, const float scale)
    {
        if (popup.tree == nullptr || popup.width <= 0.0f || popup.height <= 0.0f)
            return;
        const SkRect bounds { SkRect::MakeXYWH(std::round(popup.x * scale), std::round(popup.y * scale), std::round(popup.width * scale), std::round(popup.height * scale)) };
        SkPaint shadow {};
        shadow.setColor(SkColorSetARGB(96, 0, 0, 0));
        shadow.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, 6.0f * scale));
        canvas.drawRect(bounds.makeOffset(0.0f, 3.0f * scale), shadow);

        SkAutoCanvasRestore restore { &canvas, true };
        canvas.clipRect(bounds);
        SkPaint background {};
        background.setColor(context.palette.window_background);
        canvas.drawRect(bounds, background);
        {
            SkAutoCanvasRestore restore_origin { &canvas, true };
            canvas.translate(bounds.x(), bounds.y());
            popup.tree->draw(context, luil::interaction_snapshot {});
        }
        if (popup.border)
        {
            SkPaint border {};
            border.setColor(context.palette.tooltip_border);
            border.setStyle(SkPaint::kStroke_Style);
            border.setStrokeWidth(scale);
            const float inset { scale / 2.0f };
            canvas.drawRect(bounds.makeInset(inset, inset), border);
        }
    }

    [[nodiscard]] SkBitmap render(const preview::card& item, const luil::color_theme theme, const fonts& faces)
    {
        const float zoom { item.zoom > 0.0f ? item.zoom : 1.0f };
        preview::current = preview::board { .scale = 2.0f / zoom };
        const float scale { preview::current.scale };
        const luil::ui_style& style { luil::default_ui_style() };
        const luil::ui_color_palette palette { luil::color_palette_for(theme) };
        const luil::rect_f surface { 0.0f, 0.0f, static_cast<float>(preview::image_width), static_cast<float>(preview::image_height) };
        // 배치 자리는 물리 픽셀이다 (raster_probe.h의 규약). 배율은 element 안쪽 치수에 곱한다.
        const luil::ui_tree tree { luil::make_arranged_tree(item.build(), surface, scale, surface, &style.metrics, &style) };

        SkBitmap bitmap {};
        bitmap.allocN32Pixels(preview::image_width, preview::image_height);
        SkCanvas canvas { bitmap };
        canvas.clear(palette.window_background);
        luil::draw_context context {
            .canvas = canvas,
            .codicon_typeface = faces.codicon.get(),
            .ui_typeface = faces.ui.get(),
            .code_typeface = faces.code.get(),
            .fonts = faces.resolver,
            .palette = palette,
            .scale = scale,
            .now = preview::now,
            .metrics = style.metrics,
            .wrap_policy = style.text.wrap_policy,
            .reduce_motion = item.reduce_motion,
            .theme = theme,
        };
        const luil::interaction_snapshot interaction { item.interaction ? item.interaction() : luil::interaction_snapshot {} };
        tree.draw(context, interaction);
        if (item.popups)
            for (const luil::ui_popup& popup : item.popups(tree))
                draw_popup(canvas, context, popup, scale);
        return bitmap;
    }

    [[nodiscard]] luil::ui_image to_image(const SkBitmap& bitmap)
    {
        const int width { bitmap.width() };
        const int height { bitmap.height() };
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u);
        const SkImageInfo info { SkImageInfo::Make(width, height, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType) };
        if (bitmap.readPixels(info, pixels.data(), static_cast<std::size_t>(width) * 4u, 0, 0) == false)
            return {};
        return luil::make_rgba_image(width, height, pixels);
    }

    [[nodiscard]] bool write_file(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes)
    {
        std::ofstream stream { path, std::ios::binary };
        stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return static_cast<bool>(stream);
    }

    [[nodiscard]] std::string family_of(const SkTypeface* typeface)
    {
        if (typeface == nullptr)
            return "(none)";
        SkString name {};
        typeface->getFamilyName(&name);
        return name.c_str();
    }
}

namespace luil {
    // core가 링크로 묶어 부르는 즉시 종료 hook이다 (src/host/fail_fast.h). 플랫폼 계층을 링크하지 않아 여기서 정의한다.
    void platform_fail_fast() noexcept
    {
        std::abort();
    }
}

int main(int argc, char** argv)
{
    // `--verbose`는 팔레트와 실제 픽셀을 나란히 적는다. `--only <id>`는 그 카드만 그린다. 나머지 인자는 출력 폴더다.
    bool verbose { false };
    std::set<std::string> only {};
    std::filesystem::path output { LUIL_PREVIEW_OUTPUT_DIRECTORY };
    for (int index { 1 }; index < argc; ++index)
    {
        const std::string_view argument { argv[index] };
        if (argument == "--verbose")
            verbose = true;
        else if (argument == "--only" && index + 1 < argc)
            only.insert(argv[++index]);
        else
            output = argv[index];
    }
    std::filesystem::create_directories(output);

    static const registry_font_resolver resolver {};
    luil::set_font_fallback(&resolver);
    // 코드 폰트는 앱이 이름을 줘야 고정폭이 된다(주지 않으면 UI 폰트로 돌아온다). 데모가 Windows에서 Consolas를 주듯
    // 여기서는 macOS에 늘 있는 Menlo를 준다. 코드 에디터 카드가 실제 앱처럼 고정폭으로 그려진다.
    luil::set_configured_fonts(u8"", u8"Menlo");
    fonts faces {};
    faces.resolver = &resolver;
    faces.ui = luil::configured_ui_typeface();
    faces.code = luil::configured_code_typeface();
    if (faces.code == nullptr)
        faces.code = faces.ui;
    faces.codicon = luil::load_typeface_file(LUIL_PREVIEW_CODICON_FONT);
    std::printf("ui typeface: %s\ncode typeface: %s\ncodicon typeface: %s\nfallback for U+C800: %s\nuser language: %s\n", family_of(faces.ui.get()).c_str(), family_of(faces.code.get()).c_str(),
        family_of(faces.codicon.get()).c_str(), family_of(luil::fallback_typeface(U'저').get()).c_str(), luil::user_ui_language().c_str());
    if (faces.ui == nullptr)
    {
        std::fprintf(stderr, "no UI typeface\n");
        return 1;
    }

    std::vector<preview::card> cards {};
    for (auto group : { preview::layout_cards(), preview::control_cards(), preview::collection_cards(), preview::surface_cards() })
        for (auto& item : group)
            cards.push_back(std::move(item));

    const struct
    {
        const char* suffix;
        luil::color_theme theme;
    } themes[] { { "light", luil::color_theme::light }, { "dark", luil::color_theme::dark } };

    int failures { 0 };
    std::size_t total { 0 };
    std::size_t largest { 0 };
    std::set<std::string> seen {};
    for (const preview::card& item : cards)
    {
        if (seen.insert(item.id).second == false)
        {
            std::fprintf(stderr, "duplicate card id: %s\n", item.id.c_str());
            ++failures;
        }
        if (only.empty() == false && only.contains(item.id) == false)
            continue;
        for (const auto& variant : themes)
        {
            const SkBitmap bitmap { render(item, variant.theme, faces) };
            if (verbose && item.id == "button-states")
            {
                // 판의 바탕이 팔레트의 창 바탕인지, hover가 쉬는 버튼과 실제로 다른 색인지 본다 (물리 픽셀, 버튼 몸통 안쪽).
                const luil::ui_color_palette palette { luil::color_palette_for(variant.theme) };
                std::printf("[%s] window_background %08X corner %08X | button_hover %08X\n", variant.suffix, palette.window_background, bitmap.getColor(0, 0), palette.button_hover_background);
            }
            const luil::ui_image image { to_image(bitmap) };
            std::u8string error {};
            const std::vector<std::uint8_t> png { luil::encode_png(image, error) };
            const std::filesystem::path path { output / (item.id + "-" + variant.suffix + ".png") };
            if (png.empty() || write_file(path, png) == false)
            {
                std::fprintf(stderr, "%s: %s\n", path.c_str(), reinterpret_cast<const char*>(error.c_str()));
                ++failures;
                continue;
            }
            total += png.size();
            largest = std::max(largest, png.size());
            if (verbose)
            {
                std::u8string webp_error {};
                const std::vector<std::uint8_t> webp { luil::encode_webp_lossless(image, webp_error) };
                std::printf("%-34s png %7zu B  webp-lossless %7zu B\n", path.filename().c_str(), png.size(), webp.size());
            }
            else
                std::printf("%-34s png %7zu B\n", path.filename().c_str(), png.size());
        }
    }
    std::printf("cards %zu, png total %zu B, largest %zu B\n", cards.size(), total, largest);
    luil::set_font_fallback(nullptr);
    return failures == 0 ? 0 : 1;
}

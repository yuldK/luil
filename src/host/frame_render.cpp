#include "luil/app/frame_render.h"

#include "host/font_registry.h"
#include "host/frame_state.h"
#include "host/popup_reconcile.h"
#include "host/registry_font_resolver.h"
#include "text/skia_setup.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkSurfaceProps.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace luil {
    namespace {
        // 가족 이름 미리 보기(`draw_context::fonts`)는 창과 같은 registry가 답한다. 상태가 없어 하나를 함께 쓴다.
        const registry_font_resolver shared_resolver {};

        [[nodiscard]] int physical(const float logical, const float scale) noexcept
        {
            return static_cast<int>(std::lround(logical * scale));
        }

        // 주 창 사슬의 popup들을 부모 먼저 순서로 놓고, 앵커를 따라 더한 그림 좌표의 자리를 매긴다.
        //  - `scale`은 주 tree를 그리는 배율과 같은 값이다. `options.scale`을 그대로 쓰면 0 이하일 때 주 tree는 배율 1로
        //    그려지는데 popup만 크기 0이 되어 사라진다.
        [[nodiscard]] std::vector<overlay_layer> popup_layers(const ui_frame& frame, const render_options& options, const float scale)
        {
            std::vector<popup_placement> wanted {};
            wanted.reserve(frame.popups.size());
            for (const ui_popup& popup : frame.popups)
            {
                // 시스템 항목에 붙은 popup은 창 그림에 자리가 없다. 비어 있는 id는 앵커로 이을 수 없다.
                const bool system { popup.system_anchor.has_value() };
                wanted.push_back(popup_placement {
                    .id = popup.id,
                    .x = physical(popup.x, scale),
                    .y = physical(popup.y, scale),
                    .width = system ? 0 : physical(popup.width, scale),
                    .height = system ? 0 : physical(popup.height, scale),
                    .anchor = popup.anchor,
                });
            }
            const std::vector<std::u8string> roots { std::u8string {} };
            std::unordered_map<std::u8string, std::pair<int, int>> origins {};
            origins.emplace(std::u8string {}, std::pair { 0, 0 });
            std::vector<overlay_layer> layers {};
            for (const std::size_t index : order_popup_placements(wanted, roots))
            {
                const ui_popup& popup { frame.popups[index] };
                const popup_placement& place { wanted[index] };
                const auto anchor { origins.find(place.anchor) };
                if (anchor == origins.end() || place.width <= 0 || place.height <= 0 || popup.tree == nullptr)
                    continue;
                // 작업 영역은 그림이다 — 데스크톱 host가 모니터 안으로 미는 것과 같다.
                const int width { std::min(place.width, options.width) };
                const int height { std::min(place.height, options.height) };
                const int x { std::clamp(anchor->second.first + place.x, 0, std::max(0, options.width - width)) };
                const int y { std::clamp(anchor->second.second + place.y, 0, std::max(0, options.height - height)) };
                origins.emplace(place.id, std::pair { x, y });
                layers.push_back(overlay_layer {
                    .tree = popup.tree.get(),
                    .bounds = { x, y, width, height },
                    .border = popup.border && popup.transparent == false,
                    .interaction = interaction_for_surface(options.interaction, popup.id),
                });
            }
            return layers;
        }
    }

    ui_image render_frame(const ui_frame& frame, const render_options& options)
    {
        if (options.width <= 0 || options.height <= 0)
            return {};
        prepare_skia();
        // 0 이하(와 NaN)는 배율 1이다. 주 tree와 popup이 이 한 값을 쓴다.
        const float scale { options.scale > 0.0f ? options.scale : 1.0f };
        frame_state state {};
        state.width = options.width;
        state.height = options.height;
        state.dpi_scale = scale;
        state.theme = options.theme.value_or(resolve_color_theme(frame.appearance.theme, false, false));
        state.accent_id = frame.appearance.accent_id;
        state.high_contrast = options.high_contrast;
        // 창의 게시와 같은 규칙이다 (`with_tree_style`).
        state.style = published_style(frame).get();
        state.reduce_motion = options.reduce_motion;
        state.interaction = interaction_for_surface(options.interaction, std::u8string {});
        state.tree = frame.tree.get();
        const sk_sp<SkTypeface> code { configured_code_typeface() };
        state.code_typeface = code.get();
        state.fonts = &shared_resolver;
        state.now = options.now;
        const std::vector<overlay_layer> layers { options.popups ? popup_layers(frame, options, scale) : std::vector<overlay_layer> {} };
        state.overlays = layers;

        SkBitmap bitmap {};
        if (bitmap.tryAllocPixels(SkImageInfo::Make(options.width, options.height, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType)) == false)
            return {};
        // 회색조 글자다 — 그림은 어느 화면의 서브픽셀 배치도 모른다 (창 캡처와 같다).
        const SkSurfaceProps properties { 0, kUnknown_SkPixelGeometry };
        SkCanvas canvas { bitmap, properties };
        const sk_sp<SkTypeface> ui { configured_ui_typeface() };
        draw_frame(canvas, options.codicon_typeface.get(), ui.get(), state);
        const std::span<const std::uint8_t> pixels { static_cast<const std::uint8_t*>(bitmap.getPixels()), bitmap.computeByteSize() };
        return make_rgba_image(options.width, options.height, pixels);
    }
}

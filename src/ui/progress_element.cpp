#include "luil/ui/progress_element.h"

#include "luil/ui/draw_primitives.h"
#include "ui/severity_paint.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace luil {
    namespace {
        [[nodiscard]] ui_color fill_color(const progress_config& config, const ui_color_palette& palette) noexcept
        {
            if (config.tone.has_value() == false || *config.tone == ui_severity::info)
                return palette.accent;
            return severity_color(palette, *config.tone);
        }

        [[nodiscard]] float segment_value(const float value) noexcept
        {
            return std::isfinite(value) ? progress_element::clamp_value(value) : 0.0f;
        }
    }

    std::vector<float> progress_element::segment_extents(const progress_config& config)
    {
        std::vector<float> extents {};
        extents.reserve(config.segments.size());
        float total { 0.0f };
        for (const progress_segment& segment : config.segments)
        {
            const float extent { std::min(segment_value(segment.value), 1.0f - total) };
            extents.push_back(extent);
            total += extent;
        }
        return extents;
    }

    float progress_element::total_value(const progress_config& config)
    {
        if (config.segments.empty())
            return clamp_value(config.value);
        float total { 0.0f };
        for (const float extent : segment_extents(config))
            total += extent;
        return clamp_value(total);
    }

    progress_element::progress_element(const ui_element_id id, progress_config config)
        : ui_element { id }
        , config_ { std::move(config) }
    {
    }

    void progress_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        scale_ = context.scale > 0.0f ? context.scale : 1.0f;
        outline_ = config_.outline.value_or(context.app_style().progress.outline);
    }

    void progress_element::draw(draw_context& context, const interaction_snapshot&) const
    {
        const rect_f box { bounds() };
        const float thickness { height_for(config_) * scale_ };
        if (box.width <= 0.0f || thickness <= 0.0f)
            return;

        // 슬롯이 두께보다 높으면 가운데 눕는다.
        // 담는 쪽이 height_for로 맞춰 주는 것이 보통이지만, 라벨과 같은 줄에 놓는
        // 자리에서도 그 줄의 가운데에 서야 한다.
        const float top { box.y + (box.height - thickness) / 2.0f };
        const float radius { thickness / 2.0f };
        const SkRect track { SkRect::MakeXYWH(box.x, top, box.width, thickness) };
        context.canvas.drawRRect(SkRRect::MakeRectXY(track, radius, radius), solid_paint(context.palette.input_background));
        // 트랙 채움은 바탕과 거의 같다. 기본은 테를 둘러 막대의 길이를 보인다. 채움은 테 위에 덮인다.
        //  - 고대비의 채움은 창 바탕색이라 테 없는 모양에서도 두른다. 두르지 않으면 트랙이 사라진다.
        if (outline_ == track_outline::control_border || context.theme == color_theme::high_contrast)
            draw_inset_border(context.canvas, { box.x, top, box.width, thickness }, radius, scale_, context.palette.control_border);

        if (config_.segments.empty())
        {
            const float filled { box.width * clamp_value(config_.value) };
            if (filled <= 0.0f)
                return;
            // 채움이 짧으면 SkRRect가 반지름을 함께 줄이므로 둥근 끝이 트랙을 넘지 않는다.
            context.canvas.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(box.x, top, filled, thickness), radius, radius), solid_paint(fill_color(config_, context.palette)));
            return;
        }

        // 구간은 트랙 모양으로 잘라 이어 그린다 — 양 끝만 둥글고 구간 사이는 곧다.
        const ui_color fallback { fill_color(config_, context.palette) };
        const std::vector<float> extents { segment_extents(config_) };
        const float gap { 1.0f * scale_ };
        context.canvas.save();
        context.canvas.clipRRect(SkRRect::MakeRectXY(track, radius, radius), true);
        // 구간 경계는 픽셀에 맞춘다 — 경계가 픽셀 안에 걸치면 이웃 색이 섞여 틈이 흐려진다.
        float total { 0.0f };
        float left { box.x };
        bool previous { false };
        for (std::size_t index = 0; index < extents.size(); ++index)
        {
            if (extents[index] <= 0.0f)
                continue;
            total += extents[index];
            const float right { std::round(box.x + box.width * total) };
            // 앞에 그린 구간이 있으면 트랙 색 틈을 남긴다. 틈은 이 구간의 몫에서 뗀다.
            const float start { previous ? left + gap : left };
            const progress_segment& segment { config_.segments[index] };
            const ui_color color { segment.color != nullptr ? segment.color(context.palette) : fallback };
            if (right > start)
                context.canvas.drawRect(SkRect::MakeLTRB(start, top, right, top + thickness), solid_paint(color));
            left = right;
            previous = true;
        }
        context.canvas.restore();
    }
    access_info progress_element::accessibility() const
    {
        access_info info { .role = access_role::progress, .name = access_name(), .range = access_range { 0.0f, 1.0f, total_value(config_) } };
        // 구간 설명은 도움말이다 ("Used 40%, Reserved 20%").
        const std::vector<float> extents { segment_extents(config_) };
        for (std::size_t index = 0; index < extents.size(); ++index)
        {
            const progress_segment& segment { config_.segments[index] };
            if (segment.label.empty())
                continue;
            if (info.help.empty() == false)
                info.help += u8", ";
            const std::string percent { std::to_string(static_cast<int>(std::lround(extents[index] * 100.0f))) };
            info.help += segment.label;
            info.help += u8' ';
            info.help.append(percent.begin(), percent.end());
            info.help += u8'%';
        }
        return info;
    }
}

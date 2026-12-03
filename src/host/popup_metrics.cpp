#include "host/popup_metrics.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace luil {
    namespace {
        [[nodiscard]] int physical(const float logical, const float scale) noexcept
        {
            return std::max(1, static_cast<int>(std::lround(logical * scale)));
        }

        [[nodiscard]] int visible(const int content, const int limit) noexcept
        {
            return limit > 0 ? std::min(content, limit) : content;
        }
    }

    popup_metrics measure_popup(const float logical_width, const float logical_height, const float scale, const int visible_width_limit, const int visible_height_limit) noexcept
    {
        const float factor { scale > 0.0f ? scale : 1.0f };
        const int content_width { physical(logical_width, factor) };
        const int content_height { physical(logical_height, factor) };
        return popup_metrics {
            .width = static_cast<float>(visible(content_width, visible_width_limit)),
            .height = static_cast<float>(visible(content_height, visible_height_limit)),
            .content_width = static_cast<float>(content_width),
            .content_height = static_cast<float>(content_height),
            .scale = factor,
        };
    }

    void popup_metrics_report::adopt(factory next)
    {
        factory_ = std::move(next);
        if (factory_ == nullptr)
            reported_.reset();
    }

    app_message popup_metrics_report::take(const popup_metrics& metrics)
    {
        if (factory_ == nullptr || reported_ == metrics)
            return {};
        reported_ = metrics;
        return factory_(metrics);
    }
}

#include "theme/color_rules.h"

#include "theme/color_math.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>

namespace luil {
    namespace {
        using color_math::color_key;
        using color_math::composite;
        using color_math::contrast_between;

        constexpr float text_minimum { 4.5f };
        constexpr float line_minimum { 3.0f };
        // 비활성 창의 캡션 글이다. 활성과 구별되게 흐려야 해서 본문보다 낮다.
        constexpr float inactive_text_minimum { 3.0f };

        // 규칙 하나를 바탕 하나에서 잰 값이다.
        struct measurement
        {
            color_rule rule { color_rule::link_text };
            color_rule_surface surface { color_rule_surface::window };
            ui_color foreground { 0 };
            ui_color background { 0 };
            float contrast { 0.0f };
            float minimum { 0.0f };
        };

        // 규칙의 표다. 검사와 보정이 이 하나를 본다.
        //  - 채운 강조 위의 글자(`accent_foreground`)는 재지 않는다. 흰색과 검정 가운데 대비가 큰 쪽이라 늘 넘는다.
        template<typename visitor>
        void measure_rules(const ui_color_palette& palette, const visitor visit)
        {
            constexpr std::array surfaces { color_rule_surface::window, color_rule_surface::surface, color_rule_surface::raised };
            const std::array backgrounds { color_math::text_backgrounds(palette.window_background, palette.surface_background, palette.raised_background) };
            for (std::size_t index { 0 }; index < surfaces.size(); ++index)
            {
                const color_rule_surface surface { surfaces[index] };
                const ui_color background { backgrounds[index] };
                const auto measure = [&visit, surface](const color_rule rule, const ui_color foreground, const ui_color under, const float minimum) {
                    const ui_color shown { composite(foreground, under) };
                    visit(measurement { rule, surface, shown, under, contrast_between(shown, under), minimum });
                };

                measure(color_rule::link_text, palette.link_foreground, background, text_minimum);
                measure(color_rule::focus_ring, palette.focus_ring, background, line_minimum);
                measure(color_rule::error_text, palette.error_accent, background, text_minimum);
                measure(color_rule::success_text, palette.success_accent, background, text_minimum);

                const ui_color field { composite(palette.input_background, background) };
                measure(color_rule::placeholder_text, palette.placeholder_foreground, field, text_minimum);

                // 단추, 토글, 글을 고르는 입력 칸은 창과 표면 위에 선다.
                if (surface == color_rule_surface::raised)
                    continue;
                measure(color_rule::soft_button_text, palette.accent_emphasis_foreground, composite(palette.soft_button_background, background), text_minimum);
                measure(color_rule::soft_button_hover_text, palette.accent_emphasis_foreground, composite(palette.soft_button_hover_background, background), text_minimum);
                measure(color_rule::active_toggle_text, palette.accent_emphasis_foreground, composite(palette.active_toggle_background, background), text_minimum);
                measure(color_rule::selection_text, palette.selection_foreground, composite(palette.selection_background, field), text_minimum);
            }

            // 캡션의 글은 캡션 바탕에만 선다. 알파가 있는 캡션 바탕도 창 바탕에 얹어 잰다.
            const ui_color caption { composite(palette.caption.background, palette.window_background) };
            const auto measure_caption = [&visit, caption](const color_rule rule, const ui_color foreground, const float minimum) {
                const ui_color shown { composite(foreground, caption) };
                visit(measurement { rule, color_rule_surface::caption, shown, caption, contrast_between(shown, caption), minimum });
            };
            measure_caption(color_rule::caption_text, palette.caption.foreground, text_minimum);
            measure_caption(color_rule::inactive_caption_text, palette.caption.inactive_foreground, inactive_text_minimum);
        }

        [[nodiscard]] constexpr bool moves_emphasis(const color_rule rule) noexcept
        {
            return rule == color_rule::link_text || rule == color_rule::soft_button_text || rule == color_rule::soft_button_hover_text || rule == color_rule::active_toggle_text;
        }

        // 고른 규칙들 가운데 기준에 가장 못 미치는 비율이다. 1 이상이면 모두 지켰다.
        template<typename selector>
        [[nodiscard]] float worst_ratio(const ui_color_palette& palette, const selector selects)
        {
            float worst { std::numeric_limits<float>::max() };
            measure_rules(palette, [&worst, &selects](const measurement& value) {
                if (selects(value.rule))
                    worst = std::min(worst, value.contrast / value.minimum);
            });
            return worst;
        }

        // `start`에서 밝기만 옮겨 `ratio`가 1 이상이 되는 가장 가까운 색이다. 허락한 방향으로 검정이나 흰색까지 가도
        // 없으면 비율이 가장 큰 색이다.
        //  - 채도는 그 밝기에서 낼 수 있는 만큼 지킨다.
        template<typename measure>
        [[nodiscard]] ui_color nearest_readable(const ui_color start, const bool darker, const bool lighter, const measure ratio)
        {
            constexpr double step { 0.005 };
            float best_ratio { ratio(start) };
            if (best_ratio >= 1.0f)
                return start;

            const color_key key { color_math::key_of(start) };
            ui_color best { start };
            const auto consider = [&](const double lightness) {
                const ui_color candidate { color_math::tone_color(key, key.chroma, lightness) };
                if (const float value { ratio(candidate) }; value > best_ratio)
                {
                    best_ratio = value;
                    best = candidate;
                }
            };
            for (double distance { step }; distance < 1.0 + step && best_ratio < 1.0f; distance += step)
            {
                // 끝(검정, 흰색)은 한 번만 본다.
                if (darker && key.lightness - distance > -step)
                    consider(std::max(0.0, key.lightness - distance));
                if (lighter && key.lightness + distance < 1.0 + step)
                    consider(std::min(1.0, key.lightness + distance));
            }
            return best;
        }

        [[nodiscard]] accent_color_set correct_colors(const neutral_color_palette& neutral, const accent_tones& tones, accent_color_set colors) noexcept
        {
            ui_color_palette palette { compose_palette(neutral, colors, tones) };

            // 고른 글의 바탕은 입력 칸 쪽으로만 옮긴다. 글자에서 멀어지는 쪽이라 뒤의 규칙(그 채움 위의 강조 글자)을 어렵게
            // 하지 않는다.
            const ui_color field { composite(neutral.input_background, neutral.window_background) };
            const bool light_text { relative_luminance(composite(neutral.primary_foreground, field)) > relative_luminance(field) };
            colors.soft = nearest_readable(colors.soft, light_text, light_text == false, [&palette, &tones](const ui_color candidate) {
                palette.selection_background = with_alpha(candidate, tones.selection);
                return worst_ratio(palette, [](const color_rule rule) { return rule == color_rule::selection_text; });
            });

            palette = compose_palette(neutral, colors, tones);
            colors.emphasis_foreground = nearest_readable(colors.emphasis_foreground, true, true, [&palette](const ui_color candidate) {
                palette.link_foreground = candidate;
                palette.accent_emphasis_foreground = candidate;
                return worst_ratio(palette, moves_emphasis);
            });
            return colors;
        }
    }

    accent_definition correct_accent(const ui_color_scheme& scheme, accent_definition accent) noexcept
    {
        accent.dark = correct_colors(scheme.dark, scheme.tones, accent.dark);
        accent.light = correct_colors(scheme.light, scheme.tones, accent.light);
        return accent;
    }

    std::vector<color_scheme_issue> color_scheme_issues(const ui_color_scheme& scheme)
    {
        // 목록에 없는 id가 물러서는 색도 화면에 선다. 기본색을 뺀 목록에서는 그것이 목록 밖의 색이다.
        const std::span<const accent_definition> listed { accents_of(scheme) };
        std::vector<accent_definition> accents { listed.begin(), listed.end() };
        const accent_definition fallback { resolve_accent(scheme.accents, {}) };
        if (std::ranges::none_of(accents, [&fallback](const accent_definition& value) { return value.id == fallback.id; }))
            accents.push_back(fallback);

        std::vector<color_scheme_issue> issues {};
        for (const color_theme theme : { color_theme::dark, color_theme::light })
        {
            const neutral_color_palette& neutral { theme == color_theme::light ? scheme.light : scheme.dark };
            const auto ignores_accent = [&neutral](const color_rule rule) {
                return rule == color_rule::placeholder_text || rule == color_rule::error_text || rule == color_rule::caption_text || rule == color_rule::inactive_caption_text
                    || (rule == color_rule::success_text && neutral.success_accent != 0);
            };
            for (const accent_definition& accent : accents)
            {
                const bool first { &accent == &accents.front() };
                measure_rules(compose_palette(neutral, accent.for_theme(theme), scheme.tones), [&](const measurement& value) {
                    // 강조색과 무관한 규칙은 테마마다 한 번만 적는다.
                    const bool neutral_rule { ignores_accent(value.rule) };
                    if (value.contrast >= value.minimum || (neutral_rule && first == false))
                        return;
                    issues.push_back({
                        .rule = value.rule,
                        .surface = value.surface,
                        .theme = theme,
                        .accent_id = neutral_rule ? std::u8string_view {} : accent.id,
                        .foreground = value.foreground,
                        .background = value.background,
                        .contrast = value.contrast,
                        .minimum = value.minimum,
                    });
                });
            }
        }
        return issues;
    }
}

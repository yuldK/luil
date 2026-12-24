#include "luil/theme/ui_theme.h"

#include "luil/generated/accents.h"
#include "luil/theme/ui_style.h"
#include "text/library_text.h"
#include "theme/color_math.h"
#include "theme/style_presets.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace luil {
    using color_math::composite;
    using color_math::contrast_between;

    namespace {
        using accent_table = std::array<accent_definition, std::size(generated::accents)>;

        accent_table build_catalog() noexcept
        {
            accent_table values {};
            for (std::size_t index = 0; index < values.size(); ++index)
            {
                const generated::accent_entry& entry { generated::accents[index] };
                values[index] = accent_definition {
                    .id = entry.id,
                    .label = entry.label,
                    .swatch = entry.swatch,
                    .dark = { entry.dark[0], entry.dark[1], entry.dark[2], entry.dark[3] },
                    .light = { entry.light[0], entry.light[1], entry.light[2], entry.light[3] },
                };
            }
            return values;
        }

        // 생성 표(luil/generated/accents.h)를 한 번만 접어 놓는다.
        // 문자열과 색은 모두 정적 수명이라 복사가 없다.
        const accent_table& catalog() noexcept
        {
            static const accent_table built { build_catalog() };
            return built;
        }

        // 중립 색은 여기 없다 — assets/style.json이 원본이고 `default_ui_style()`이 그것이다.
        // 팔레트 합성(`compose_palette`)이 그 위에 accent 4역할과 tone을 얹는다.

        // 실행 시점 accent의 키다.
        // platform 스레드가 쓰고 logic·UI 스레드가 읽으므로 원자 하나에 담는다.
        // 하위 32비트가 색, 그 위 1비트가 "서 있음"이다.
        constexpr std::uint64_t system_accent_present_bit { std::uint64_t { 1 } << 32U };
        std::atomic<std::uint64_t> system_accent_key { 0 };

        [[nodiscard]] std::array<ui_color, 3> text_backgrounds(const neutral_color_palette& neutral) noexcept
        {
            return color_math::text_backgrounds(neutral.window_background, neutral.surface_background, neutral.raised_background);
        }

        // 옅은 위험 단추의 글자색이다. 오류색에서 본문색 쪽으로 8분의 1씩 옮겨, 채움 `fill`을 세 바탕에 얹은 색 모두와
        // 4.5:1 이상인 첫 색이고, 없으면 본문색이다.
        //  - 색조를 지키려고 필요한 만큼만 옮긴다. 테마 이름으로 고르지 않는 것은 초점 테와 같다.
        [[nodiscard]] ui_color danger_foreground_for(const neutral_color_palette& neutral, const ui_color fill) noexcept
        {
            constexpr int steps { 8 };
            const std::array backgrounds { text_backgrounds(neutral) };
            ui_color candidate { 0 };
            for (int step = 0; step <= steps; ++step)
            {
                candidate = composite(with_alpha(neutral.primary_foreground, static_cast<float>(step) / static_cast<float>(steps)), neutral.error_accent);
                if (std::ranges::all_of(backgrounds, [candidate, fill](const ui_color background) { return contrast_between(candidate, composite(fill, background)) >= 4.5f; }))
                    break;
            }
            return candidate;
        }

        // 비활성 창의 캡션 글자색이다. 활성 글자를 캡션 바탕 쪽으로 섞은 색 가운데 `target`에 닿는 가장 흐린 색이다.
        //  - 비활성 창의 제목은 꺼진 컨트롤이 아니라 창을 고를 때 읽는 글이다. 그래서 비활성 글자색을 쓰지 않는다.
        //  - 목표는 4.5:1이다. 활성 글자의 대비가 낮아 흐려진 것이 보이지 않으면 활성의 4분의 3까지 낮추되 3:1은 지킨다.
        //    활성 글자가 3:1에 못 미치면 더 흐리지 않고 그대로 쓴다.
        [[nodiscard]] ui_color inactive_caption_foreground_for(const neutral_color_palette& neutral) noexcept
        {
            const ui_color background { composite(neutral.caption.background, neutral.window_background) };
            const ui_color active { composite(neutral.caption.foreground, background) };
            const float active_contrast { contrast_between(active, background) };
            const float target { std::clamp(active_contrast * 0.75f, 3.0f, 4.5f) };
            if (active_contrast <= target)
                return neutral.caption.foreground;

            const auto mixed = [active, background](const std::uint32_t amount) { return composite((active & 0x00ffffffU) | (amount << 24U), background); };
            // `faint`는 모자라고 `readable`은 넘는 양이다. 둘이 이웃할 때까지 좁힌다.
            std::uint32_t faint { 0 };
            std::uint32_t readable { 255 };
            while (readable - faint > 1U)
            {
                const std::uint32_t middle { (faint + readable) / 2U };
                (contrast_between(mixed(middle), background) >= target ? readable : faint) = middle;
            }
            return mixed(readable);
        }

        // 초점 테의 색이다. 강조색, hover, 강조 글자 차례로 세 바탕 모두와 3:1 이상인 첫 색이고, 없으면 마지막이다.
        //  - 테마 이름으로 고르지 않는다. 합성은 자기가 어두운 쪽인지 모르고, 앱은 `dark`에 밝은 바탕을 둘 수 있다.
        [[nodiscard]] ui_color focus_ring_for(const neutral_color_palette& neutral, const accent_color_set& accent) noexcept
        {
            const std::array backgrounds { text_backgrounds(neutral) };
            for (const ui_color candidate : { accent.accent, accent.hover })
            {
                if (std::ranges::all_of(backgrounds, [candidate](const ui_color background) { return contrast_between(candidate, background) >= 3.0f; }))
                    return candidate;
            }
            return accent.emphasis_foreground;
        }
    }

    float relative_luminance(const ui_color color) noexcept
    {
        const double red { color_math::linear_channel(static_cast<double>((color >> 16U) & 0xFFU) / 255.0) };
        const double green { color_math::linear_channel(static_cast<double>((color >> 8U) & 0xFFU) / 255.0) };
        const double blue { color_math::linear_channel(static_cast<double>(color & 0xFFU) / 255.0) };
        return static_cast<float>(0.2126 * red + 0.7152 * green + 0.0722 * blue);
    }

    bool is_dark_background(const ui_color color) noexcept
    {
        // 흰 글자와의 대비가 검은 글자와의 대비 이상이면 어두운 바탕이다
        // (WCAG 대비식 (L1+0.05)/(L2+0.05)에서 두 대비가 같아지는 밝기가 0.179다).
        return relative_luminance(color) <= 0.179f;
    }

    ui_color foreground_on(const ui_color background) noexcept
    {
        // 검정을 조금이라도 띄우면 중간 밝기 바탕에서 대비가 크게 준다 (20/255만 띄워도 4.9:1이 4.3:1이 된다).
        return is_dark_background(background) ? make_ui_color(255, 255, 255) : make_ui_color(0, 0, 0);
    }

    ui_color_palette compose_palette(const neutral_color_palette& neutral, const accent_color_set& accent, const accent_tones& tones) noexcept
    {
        // 빠진 중립 색(0)은 여기서 물러선다. 생성기가 아니라 합성이 하므로 JSON과 손으로 채운 `ui_style`이 같은 규칙이다.
        const ui_color success { neutral.success_accent != 0 ? neutral.success_accent : accent.accent };
        const ui_color placeholder { neutral.placeholder_foreground != 0 ? neutral.placeholder_foreground : with_alpha(neutral.primary_foreground, 0.5f) };
        caption_color_palette caption { neutral.caption };
        if (caption.inactive_foreground == 0)
            caption.inactive_foreground = inactive_caption_foreground_for(neutral);

        const ui_color danger { with_alpha(neutral.error_accent, tones.danger_button) };
        const ui_color danger_hover { with_alpha(neutral.error_accent, tones.danger_button_hover) };
        const ui_color danger_pressed { with_alpha(neutral.error_accent, tones.danger_button_pressed) };
        return ui_color_palette {
            .window_background = neutral.window_background,
            .surface_background = neutral.surface_background,
            .primary_foreground = neutral.primary_foreground,
            .secondary_foreground = neutral.secondary_foreground,
            .disabled_foreground = neutral.disabled_foreground,
            .divider = neutral.divider,
            .input_background = neutral.input_background,
            .input_border = neutral.input_border,
            .control_border = neutral.control_border,
            .group_border = neutral.group_border,
            .accent = accent.accent,
            .accent_hover = accent.hover,
            .accent_soft = accent.soft,
            .accent_emphasis_foreground = accent.emphasis_foreground,
            .accent_foreground = foreground_on(accent.accent),
            .error_foreground = foreground_on(neutral.error_accent),
            // 파생 역할은 accent 위에 tone을 얹은 것이다.
            // 어느 역할에 얹는지는 여기가 정하고, 양은 tone이 정한다.
            .accent_pressed = with_alpha(accent.accent, tones.pressed),
            .soft_button_background = with_alpha(accent.soft, tones.soft_button),
            .soft_button_hover_background = with_alpha(accent.hover, tones.soft_button_hover),
            .active_toggle_background = with_alpha(accent.soft, tones.active_toggle),
            .selection_background = with_alpha(accent.soft, tones.selection),
            // 옅은 선택 위의 글자는 본문 글자 그대로다 — 고대비만 highlight 짝으로 바꾼다.
            .selection_foreground = neutral.primary_foreground,
            .row_selection_background = with_alpha(accent.soft, tones.row_selection),
            .drop_target_background = with_alpha(accent.accent, tones.drop_target),
            .danger_button_background = danger,
            .danger_button_hover_background = danger_hover,
            .danger_button_pressed_background = danger_pressed,
            .warning_accent = neutral.warning_accent,
            .error_accent = neutral.error_accent,
            .button_hover_background = neutral.button_hover_background,
            .button_hover_foreground = neutral.button_hover_foreground,
            .button_pressed_background = neutral.button_pressed_background,
            .tooltip_background = neutral.tooltip_background,
            .tooltip_border = neutral.tooltip_border,
            .content_shadow = neutral.content_shadow,
            .notice_background = neutral.notice_background,
            .raised_background = neutral.raised_background,
            .thumb_background = neutral.thumb_background,
            .backdrop_background = neutral.backdrop_background,
            .caption = caption,
            .document_added_background = with_alpha(success, tones.document_change),
            .document_removed_background = with_alpha(neutral.error_accent, tones.document_change),
            .document_changed_background = with_alpha(neutral.warning_accent, tones.document_change),
            .document_search_background = with_alpha(accent.soft, tones.document_search),
            .document_search_foreground = neutral.primary_foreground,
            // 구문 색
            .syntax_keyword = neutral.syntax_keyword,
            .syntax_string = neutral.syntax_string,
            .syntax_comment = neutral.syntax_comment,
            .syntax_number = neutral.syntax_number,
            .syntax_type = neutral.syntax_type,
            .syntax_function = neutral.syntax_function,
            .link_foreground = accent.emphasis_foreground,
            .focus_ring = focus_ring_for(neutral, accent),
            .placeholder_foreground = placeholder,
            .success_accent = success,
            .danger_button_foreground = danger_foreground_for(neutral, danger),
            .danger_button_hover_foreground = danger_foreground_for(neutral, danger_hover),
            .danger_button_pressed_foreground = danger_foreground_for(neutral, danger_pressed),
        };
    }

    ui_color_palette high_contrast_palette_for(const high_contrast_colors& colors) noexcept
    {
        // 고대비는 사용자가 고른 시스템 색을 그대로 옮긴다.
        // 알파를 섞거나 밝기를 바꾸면 사용자가 맞춰 둔 대비가 무너진다.
        return ui_color_palette {
            .window_background = colors.window_background,
            .surface_background = colors.window_background,
            .primary_foreground = colors.window_foreground,
            // 고대비는 알파를 섞지 않는다 — 보조·구분선도 온전한 전경색이고
            // 비활성만 시스템의 GRAYTEXT를 쓴다.
            .secondary_foreground = colors.window_foreground,
            .disabled_foreground = colors.disabled_foreground,
            .divider = colors.window_foreground,
            .input_background = colors.window_background,
            .input_border = colors.window_foreground,
            .control_border = colors.window_foreground,
            .group_border = colors.window_foreground,
            // 키 컬러는 쓰지 않는다.
            // 강조는 hotlight, 선택·hover는 highlight 짝이 맡는다.
            .accent = colors.emphasis,
            .accent_hover = colors.emphasis,
            .accent_soft = colors.highlight_background,
            .accent_emphasis_foreground = colors.highlight_foreground,
            // 채운 강조색(hotlight)과 오류색(창 전경색) 위의 글자는 창 바탕색이다.
            .accent_foreground = colors.window_background,
            .error_foreground = colors.window_background,
            // 파생 역할도 알파 없이 highlight 짝으로 접는다.
            // 옅은 강조 버튼(고른 토글, 대화 상자의 강조 단추)도 highlight 짝이다. 그 글자는
            // `accent_emphasis_foreground`라 버튼 표면에 깔면 바탕과 글자가 같은 색이 되기도 한다.
            .accent_pressed = colors.highlight_background,
            .soft_button_background = colors.highlight_background,
            .soft_button_hover_background = colors.highlight_background,
            .active_toggle_background = colors.highlight_background,
            .selection_background = colors.highlight_background,
            .selection_foreground = colors.highlight_foreground,
            // 고른 행의 채움은 접는다 — 행의 글자는 앱이 그려 highlight 글자로 바꿀 수
            // 없으니, 온전한 highlight를 깔면 글이 사라진다. 왼쪽 표식(`accent`)이 남는다.
            .row_selection_background = make_ui_color(0, 0, 0, 0),
            .drop_target_background = colors.highlight_background,
            .danger_button_background = colors.button_background,
            .danger_button_hover_background = colors.highlight_background,
            .danger_button_pressed_background = colors.highlight_background,
            .warning_accent = colors.window_foreground,
            .error_accent = colors.window_foreground,
            .button_hover_background = colors.highlight_background,
            .button_hover_foreground = colors.highlight_foreground,
            .button_pressed_background = colors.highlight_background,
            .tooltip_background = colors.window_background,
            .tooltip_border = colors.window_foreground,
            .content_shadow = colors.window_foreground,
            .notice_background = colors.window_background,
            // 고대비의 올라온 면은 창 바탕으로 접는다. 배지의 테·머리행의 구분선·토스트의 테가 경계를 남긴다.
            .raised_background = colors.window_background,
            // 고른 칸은 고른 행과 같은 highlight 짝이다. 그 위 글자는 `selection_foreground`가 맡는다.
            .thumb_background = colors.highlight_background,
            // 고대비에는 배경 효과가 서지 않는다. 그래도 값은 창 바탕으로 채워 둔다.
            .backdrop_background = colors.window_background,
            .caption = {
                .background = colors.button_background,
                .foreground = colors.button_foreground,
                .button_hover_background = colors.highlight_background,
                .button_hover_foreground = colors.highlight_foreground,
                .close_button_hover_background = colors.highlight_background,
                .close_button_hover_foreground = colors.highlight_foreground,
                .inactive_foreground = colors.disabled_foreground,
            },
            .document_added_background = colors.window_background,
            .document_removed_background = colors.window_background,
            .document_changed_background = colors.window_background,
            .document_search_background = colors.highlight_background,
            .document_search_foreground = colors.highlight_foreground,
            // 구문 색은 모두 창 글자색으로 접는다. 색으로 갈리던 토큰이 한 색이 되므로 렉서는 굵기·기울임으로도 가른다.
            .syntax_keyword = colors.window_foreground,
            .syntax_string = colors.window_foreground,
            .syntax_comment = colors.window_foreground,
            .syntax_number = colors.window_foreground,
            .syntax_type = colors.window_foreground,
            .syntax_function = colors.window_foreground,
            // 링크와 성공은 hotlight, 초점 테는 선택과 같은 highlight, 자리 표시 글은 GRAYTEXT다.
            // `accent_emphasis_foreground`는 highlight 글자라 창 바탕에 그으면 보이지 않는다.
            .link_foreground = colors.emphasis,
            .focus_ring = colors.highlight_background,
            .placeholder_foreground = colors.disabled_foreground,
            .success_accent = colors.emphasis,
            // 쉼의 위험 단추는 단추 표면이라 그 짝 글자색이고, hover·눌림은 highlight 짝이다.
            .danger_button_foreground = colors.button_foreground,
            .danger_button_hover_foreground = colors.highlight_foreground,
            .danger_button_pressed_foreground = colors.highlight_foreground,
        };
    }

    const accent_color_set& accent_definition::for_theme(const color_theme theme) const noexcept
    {
        switch (theme)
        {
        case color_theme::light:
            return light;
        case color_theme::high_contrast:
        case color_theme::dark:
        default:
            return dark;
        }
    }

    std::span<const accent_definition> accent_catalog() noexcept
    {
        return { catalog().data(), catalog().size() };
    }

    accent_definition accent_for(const std::u8string_view id) noexcept
    {
        // 실행 시점 항목이 먼저다.
        // 서 있지 않으면 아래의 기본색 경로로 물러선다 — 저장된 값은 그대로 둔다.
        if (id == system_accent_id)
        {
            if (std::optional<accent_definition> value { system_accent() }; value.has_value())
                return *value;
        }
        for (const accent_definition& value : catalog())
            if (value.id == id)
                return value;
        // 목록에 없는 id는 기본 색으로 물러선다.
        // 생성 script가 기본 id의 존재를 보장하므로 첫 항목 fallback은 실제로 도달하지 않는다.
        for (const accent_definition& value : catalog())
            if (value.id == default_accent_id)
                return value;
        return catalog().front();
    }

    bool accent_exists(const std::u8string_view id) noexcept
    {
        // 실행 시점 항목은 서 있을 때만 "있다"다.
        // OS를 읽지 못한 채로 저장된 `system`은 지금 물러설 값이라 경고가 맞다.
        if (id == system_accent_id)
            return system_accent().has_value();
        for (const accent_definition& value : catalog())
            if (value.id == id)
                return true;
        return false;
    }

    std::u8string_view accent_label(const accent_definition& accent) noexcept
    {
        // 시스템 항목과 카탈로그 밖의 항목은 찾지 못해 `label`이다. 시스템 항목의 `label`은 이미 고른 언어다.
        // 앱이 카탈로그의 id를 자기 색과 이름으로 바꾼 항목은 이름이 달라 앱의 글이 그대로 선다. 프리셋이 더한 항목은
        // 프리셋의 표에서 찾는다.
        for (const generated::accent_entry& entry : generated::accents)
        {
            if (accent.id != entry.id || accent.label != entry.label)
                continue;

            const std::span<const generated::accent_name> names { generated::accent_names + entry.first_name, entry.name_count };
            for (std::u8string_view tag { library_strings().tag() }; tag.empty() == false; tag = parent_language_tag(tag))
            {
                for (const generated::accent_name& name : names)
                {
                    if (same_language_tag(name.language, tag))
                        return name.label;
                }
            }
            return accent.label;
        }
        const std::u8string_view preset_label { preset_accent_label(accent) };
        return preset_label.empty() ? accent.label : preset_label;
    }

    accent_definition make_system_accent(const ui_color key, const accent_ramp& ramp) noexcept
    {
        accent_definition value {};
        value.id = system_accent_id;
        // 표는 이 층보다 아래(`src/text`)에 선다. 부를 때마다 합성하므로 언어를 바꾸면 다음 조회부터 새 이름이다.
        value.label = library_text::text(library_strings(), library_text::key::system_accent_label);
        value.dark = color_math::ramp_colors(key, ramp.dark);
        value.light = color_math::ramp_colors(key, ramp.light);
        value.swatch = value.dark.soft;
        return value;
    }

    void set_system_accent(const std::optional<ui_color> key) noexcept
    {
        system_accent_key.store(key.has_value() ? (system_accent_present_bit | *key) : 0, std::memory_order_relaxed);
    }

    std::optional<accent_definition> system_accent(const accent_ramp& ramp) noexcept
    {
        const std::uint64_t stored { system_accent_key.load(std::memory_order_relaxed) };
        if ((stored & system_accent_present_bit) == 0)
            return std::nullopt;
        return make_system_accent(static_cast<ui_color>(stored & 0xFFFFFFFFU), ramp);
    }

    ui_color_palette color_palette_for(const color_theme theme, const accent_definition& accent) noexcept
    {
        return color_palette_for(default_ui_style(), theme, accent);
    }

    ui_color_palette color_palette_for(const color_theme theme) noexcept
    {
        return color_palette_for(theme, accent_for(default_accent_id));
    }

    color_theme resolve_color_theme(const theme_preference preference, const bool high_contrast, const bool system_prefers_light) noexcept
    {
        // 고대비는 접근성 설정이라 어떤 선호보다 세다.
        if (high_contrast)
            return color_theme::high_contrast;
        switch (preference)
        {
        case theme_preference::light:
            return color_theme::light;
        case theme_preference::dark:
            return color_theme::dark;
        case theme_preference::system:
        default:
            return system_prefers_light ? color_theme::light : color_theme::dark;
        }
    }
}

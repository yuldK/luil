#include "luil/theme/ui_style.h"
#include "theme/color_math.h"
#include "theme/color_rules.h"

#include <algorithm>
#include <functional>
#include <mutex>
#include <set>
#include <utility>

namespace luil {
    struct accent_list::contents
    {
        std::vector<accent_definition> items {};
        std::u8string default_id {};
        std::optional<accent_ramp> ramp {};
    };

    // 목록의 저장을 짓는 유일한 길이다.
    struct accent_list_access
    {
        [[nodiscard]] static accent_list make(std::vector<accent_definition> items, const std::u8string_view default_id, const std::optional<accent_ramp>& ramp)
        {
            accent_list list {};
            list.contents_ = std::make_shared<const accent_list::contents>(accent_list::contents { std::move(items), std::u8string { default_id }, ramp });
            return list;
        }

        [[nodiscard]] static bool follows_catalog(const accent_list& list) noexcept
        {
            return list.contents_ == nullptr;
        }
    };

    namespace {
        // 실행 중에 온 글의 한 벌이다. 같은 글은 다시 쓴다.
        //  - `accent_definition`의 글은 정적 수명이라, 게시된 frame이 프로세스가 끝나는 동안에도 읽을 수 있다. 저장을
        //    지우지 않는다.
        [[nodiscard]] std::u8string_view keep_text(const std::u8string_view text)
        {
            struct kept_texts
            {
                std::mutex lock {};
                std::set<std::u8string, std::less<>> values {};
            };
            static kept_texts& kept { *new kept_texts {} };

            const std::scoped_lock guard { kept.lock };
            const auto found { kept.values.find(text) };
            return found != kept.values.end() ? *found : *kept.values.emplace(text).first;
        }

        [[nodiscard]] bool usable_id(const std::u8string_view id) noexcept
        {
            return id.empty() == false && id != system_accent_id;
        }

        [[nodiscard]] accent_definition definition_of(const accent_key& accent, const accent_ramp& ramp)
        {
            const accent_color_set dark { color_math::ramp_colors(accent.key, ramp.dark) };
            return {
                .id = keep_text(accent.id),
                .label = keep_text(accent.label),
                .swatch = dark.soft,
                .dark = dark,
                .light = color_math::ramp_colors(accent.key, ramp.light),
            };
        }

        [[nodiscard]] accent_color_set opaque_colors(const accent_color_set& colors) noexcept
        {
            return {
                .accent = with_alpha(colors.accent, 1.0f),
                .hover = with_alpha(colors.hover, 1.0f),
                .soft = with_alpha(colors.soft, 1.0f),
                .emphasis_foreground = with_alpha(colors.emphasis_foreground, 1.0f),
            };
        }

        [[nodiscard]] accent_definition definition_of(const accent_spec& accent, const accent_ramp&)
        {
            const accent_color_set dark { opaque_colors(accent.dark) };
            return {
                .id = keep_text(accent.id),
                .label = keep_text(accent.label),
                .swatch = accent.swatch != 0 ? with_alpha(accent.swatch, 1.0f) : dark.soft,
                .dark = dark,
                .light = opaque_colors(accent.light),
            };
        }

        // 카탈로그 항목을 다른 사다리로 다시 지은 것이다. 두 테마가 저마다 자기 `accent`를 키로 삼아, 손으로 맞춘 테마 사이의
        // 색상 차이와 흐린 정도가 남는다.
        [[nodiscard]] accent_definition rebuilt(accent_definition accent, const accent_ramp& ramp) noexcept
        {
            accent.dark = color_math::ramp_colors(accent.dark.accent, ramp.dark);
            accent.light = color_math::ramp_colors(accent.light.accent, ramp.light);
            accent.swatch = accent.dark.soft;
            return accent;
        }

        // 같은 id는 제자리에서 바꾸고, 새 id는 끝에 더한다.
        void place(std::vector<accent_definition>& items, const accent_definition& accent)
        {
            const auto found { std::ranges::find(items, accent.id, &accent_definition::id) };
            if (found != items.end())
                *found = accent;
            else
                items.push_back(accent);
        }

        template<typename accent_source>
        [[nodiscard]] bool add_corrected(ui_color_scheme& scheme, const accent_source& accent)
        {
            if (usable_id(accent.id) == false)
                return false;

            const std::span<const accent_definition> current { scheme.accents.items() };
            std::vector<accent_definition> items { current.begin(), current.end() };
            place(items, correct_accent(scheme, definition_of(accent, scheme.accents.ramp().value_or(accent_ramp {}))));
            scheme.accents = accent_list_access::make(std::move(items), scheme.accents.default_id(), scheme.accents.ramp());
            return true;
        }

        template<typename accent_source>
        [[nodiscard]] bool add_corrected(ui_style& style, const accent_source& accent)
        {
            ui_color_scheme scheme { color_scheme_of(style) };
            if (add_corrected(scheme, accent) == false)
                return false;
            style.accents = std::move(scheme.accents);
            return true;
        }

        [[nodiscard]] bool remove_from(accent_list& accents, const std::u8string_view id)
        {
            const std::span<const accent_definition> current { accents.items() };
            std::vector<accent_definition> items { current.begin(), current.end() };
            if (std::erase_if(items, [id](const accent_definition& accent) { return accent.id == id; }) == 0)
                return false;
            accents = accent_list_access::make(std::move(items), accents.default_id(), accents.ramp());
            return true;
        }
    }

    std::span<const accent_definition> accent_list::items() const noexcept
    {
        return contents_ != nullptr ? std::span<const accent_definition> { contents_->items } : accent_catalog();
    }

    std::u8string_view accent_list::default_id() const noexcept
    {
        return contents_ != nullptr ? std::u8string_view { contents_->default_id } : std::u8string_view {};
    }

    std::optional<accent_ramp> accent_list::ramp() const noexcept
    {
        return contents_ != nullptr ? contents_->ramp : std::nullopt;
    }

    bool accent_list::operator==(const accent_list& other) const noexcept
    {
        return contents_ == other.contents_
            || (default_id() == other.default_id() && ramp() == other.ramp() && std::ranges::equal(items(), other.items()));
    }

    accent_list make_accent_list(const accent_list_config& config)
    {
        std::vector<accent_definition> items {};
        if (config.inherit)
        {
            for (const accent_definition& accent : accent_catalog())
            {
                if (std::ranges::find(config.remove, accent.id) == config.remove.end())
                    items.push_back(config.ramp.has_value() ? rebuilt(accent, *config.ramp) : accent);
            }
        }

        const accent_ramp ramp { config.ramp.value_or(accent_ramp {}) };
        for (const auto& item : config.items)
        {
            std::visit([&items, &ramp](const auto& accent) {
                if (usable_id(accent.id))
                    place(items, definition_of(accent, ramp));
            }, item);
        }
        return accent_list_access::make(std::move(items), config.default_id, config.ramp);
    }

    void correct_accents(ui_color_scheme& scheme)
    {
        if (accent_list_access::follows_catalog(scheme.accents))
            return;
        const std::span<const accent_definition> current { scheme.accents.items() };
        std::vector<accent_definition> items { current.begin(), current.end() };
        for (accent_definition& accent : items)
            accent = correct_accent(scheme, accent);
        scheme.accents = accent_list_access::make(std::move(items), scheme.accents.default_id(), scheme.accents.ramp());
    }

    accent_definition resolve_accent(const accent_list& accents, const std::u8string_view id) noexcept
    {
        const std::span<const accent_definition> items { accents.items() };
        const std::optional<accent_ramp> ramp { accents.ramp() };
        for (const std::u8string_view wanted : { id, accents.default_id(), std::u8string_view { default_accent_id } })
        {
            if (wanted == system_accent_id)
            {
                if (const std::optional<accent_definition> system { system_accent(ramp.value_or(accent_ramp {})) }; system.has_value())
                    return *system;
            }
            if (const auto found { std::ranges::find(items, wanted, &accent_definition::id) }; found != items.end())
                return *found;
        }
        // 목록이 라이브러리 기본색까지 뺐다. 카탈로그의 것을 이 테마의 사다리로 짓는다.
        const accent_definition fallback { accent_for(default_accent_id) };
        return ramp.has_value() ? rebuilt(fallback, *ramp) : fallback;
    }

    std::span<const accent_definition> accents_of(const ui_style& style) noexcept
    {
        return style.accents.items();
    }

    std::span<const accent_definition> accents_of(const ui_color_scheme& scheme) noexcept
    {
        return scheme.accents.items();
    }

    accent_definition accent_for(const ui_style& style, const std::u8string_view id) noexcept
    {
        return resolve_accent(style.accents, id);
    }

    bool add_accent(ui_style& style, const accent_key& accent)
    {
        return add_corrected(style, accent);
    }

    bool add_accent(ui_style& style, const accent_spec& accent)
    {
        return add_corrected(style, accent);
    }

    bool add_accent(ui_color_scheme& scheme, const accent_key& accent)
    {
        return add_corrected(scheme, accent);
    }

    bool add_accent(ui_color_scheme& scheme, const accent_spec& accent)
    {
        return add_corrected(scheme, accent);
    }

    bool remove_accent(ui_style& style, const std::u8string_view id)
    {
        return remove_from(style.accents, id);
    }

    bool remove_accent(ui_color_scheme& scheme, const std::u8string_view id)
    {
        return remove_from(scheme.accents, id);
    }

    std::shared_ptr<const ui_style> with_accents(const ui_style& style, const std::span<const accent_key> accents)
    {
        auto copy { std::make_shared<ui_style>(style) };
        for (const accent_key& accent : accents)
            add_accent(*copy, accent);
        return copy;
    }
}

#include "luil/generated/style_presets.h"
#include "luil/theme/ui_style.h"
#include "text/library_text.h"
#include "theme/color_rules.h"
#include "theme/style_presets.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <mutex>
#include <utility>

namespace luil {
    namespace {
        constexpr std::u8string_view default_preset_id { u8"default" };

        // 라이브러리 언어로 고른 글이다. 맞는 언어가 없으면 첫 칸(`ko`)이다.
        [[nodiscard]] std::u8string_view text_in_language(const std::span<const preset_text> texts) noexcept
        {
            for (std::u8string_view tag { library_strings().tag() }; tag.empty() == false; tag = parent_language_tag(tag))
            {
                for (const preset_text& value : texts)
                {
                    if (same_language_tag(value.language, tag))
                        return value.text;
                }
            }
            return texts.empty() ? std::u8string_view {} : texts.front().text;
        }

        [[nodiscard]] accent_list list_from(const preset_accents& source)
        {
            accent_list_config config {
                .default_id = std::u8string { source.default_id },
                .inherit = source.inherit,
                .ramp = source.ramp,
                .remove = { source.remove.begin(), source.remove.end() },
            };
            for (const preset_accent& item : source.items)
            {
                std::u8string id { item.id };
                // 목록의 `label`은 `ko` 글이고, 다른 언어의 이름은 `accent_label`이 표에서 찾는다.
                std::u8string label { item.label.front().text };
                if (item.key != 0)
                    config.items.push_back(accent_key { std::move(id), std::move(label), item.key });
                else
                    config.items.push_back(accent_spec { std::move(id), std::move(label), item.dark, item.light, item.swatch });
            }
            return make_accent_list(config);
        }

        [[nodiscard]] bool built_in_id(const std::u8string_view id) noexcept
        {
            return id == default_preset_id || std::ranges::find(generated::style_presets, id, &style_preset_entry::id) != generated::style_presets.end();
        }

        // 프리셋 파일의 이름과 같은 규칙이다.
        [[nodiscard]] bool usable_id(const std::u8string_view id) noexcept
        {
            return id.empty() == false
                && std::ranges::all_of(id, [](const char8_t value) { return (value >= u8'a' && value <= u8'z') || (value >= u8'0' && value <= u8'9') || value == u8'-'; });
        }

        // 색 테마나 모양 세트 한쪽의 목록이다.
        template<typename preset_value>
        struct preset_shelf
        {
            struct app_entry
            {
                style_preset_info info {};
                std::shared_ptr<const preset_value> value {};
            };

            // 내장 표와 같은 차례이고 마지막 칸이 `default`다. 처음 찾을 때 채운다.
            std::array<std::shared_ptr<const preset_value>, generated::style_presets.size() + 1> built_in {};
            std::vector<app_entry> app {};
        };

        struct preset_registry
        {
            std::mutex lock {};
            preset_shelf<ui_color_scheme> colors {};
            preset_shelf<ui_shape_style> shapes {};
        };

        // 프로세스가 끝나는 동안에도 다른 thread가 찾을 수 있으므로 지우지 않는다.
        [[nodiscard]] preset_registry& registry()
        {
            static preset_registry& value { *new preset_registry {} };
            return value;
        }

        [[nodiscard]] bool holds(const style_preset_entry& entry, const preset_shelf<ui_color_scheme>&) noexcept
        {
            return entry.colors != nullptr;
        }

        [[nodiscard]] bool holds(const style_preset_entry& entry, const preset_shelf<ui_shape_style>&) noexcept
        {
            return entry.shape != nullptr;
        }

        [[nodiscard]] ui_color_scheme value_of(const style_preset_entry& entry, const preset_shelf<ui_color_scheme>&)
        {
            return {
                .dark = entry.colors->dark,
                .light = entry.colors->light,
                .tones = entry.colors->tones,
                .accents = entry.colors->accents != nullptr ? list_from(*entry.colors->accents) : accent_list {},
            };
        }

        [[nodiscard]] ui_shape_style value_of(const style_preset_entry& entry, const preset_shelf<ui_shape_style>&)
        {
            return *entry.shape;
        }

        [[nodiscard]] ui_color_scheme default_of(const preset_shelf<ui_color_scheme>&)
        {
            return color_scheme_of(default_ui_style());
        }

        [[nodiscard]] ui_shape_style default_of(const preset_shelf<ui_shape_style>&)
        {
            return shape_style_of(default_ui_style());
        }

        template<typename preset_value>
        [[nodiscard]] std::vector<style_preset_info> list_presets(preset_shelf<preset_value> preset_registry::* const side)
        {
            preset_registry& presets { registry() };
            const std::scoped_lock guard { presets.lock };
            const preset_shelf<preset_value>& shelf { presets.*side };

            const auto built_in_info = [](const std::u8string_view id, const std::span<const preset_text> label, const std::span<const preset_text> description) {
                return style_preset_info { std::u8string { id }, std::u8string { text_in_language(label) }, std::u8string { text_in_language(description) }, true };
            };
            std::vector<style_preset_info> values { built_in_info(default_preset_id, generated::default_style_label, generated::default_style_description) };
            for (const style_preset_entry& entry : generated::style_presets)
            {
                if (holds(entry, shelf))
                    values.push_back(built_in_info(entry.id, entry.label, entry.description));
            }
            for (const auto& entry : shelf.app)
                values.push_back(entry.info);
            return values;
        }

        template<typename preset_value>
        [[nodiscard]] std::shared_ptr<const preset_value> find_preset(preset_shelf<preset_value> preset_registry::* const side, const std::u8string_view id)
        {
            preset_registry& presets { registry() };
            const std::scoped_lock guard { presets.lock };
            preset_shelf<preset_value>& shelf { presets.*side };

            if (id == default_preset_id)
            {
                std::shared_ptr<const preset_value>& kept { shelf.built_in.back() };
                if (kept == nullptr)
                    kept = std::make_shared<const preset_value>(default_of(shelf));
                return kept;
            }
            for (std::size_t index { 0 }; index < generated::style_presets.size(); ++index)
            {
                const style_preset_entry& entry { generated::style_presets[index] };
                if (entry.id != id || holds(entry, shelf) == false)
                    continue;
                std::shared_ptr<const preset_value>& kept { shelf.built_in[index] };
                if (kept == nullptr)
                    kept = std::make_shared<const preset_value>(value_of(entry, shelf));
                return kept;
            }
            for (const auto& entry : shelf.app)
            {
                if (entry.info.id == id)
                    return entry.value;
            }
            return {};
        }

        template<typename preset_value>
        [[nodiscard]] bool register_preset(preset_shelf<preset_value> preset_registry::* const side, style_preset_info info, std::shared_ptr<const preset_value> value)
        {
            info.built_in = false;
            preset_registry& presets { registry() };
            const std::scoped_lock guard { presets.lock };
            auto& entries { (presets.*side).app };
            const auto found { std::ranges::find_if(entries, [&info](const auto& entry) { return entry.info.id == info.id; }) };
            if (found != entries.end())
                *found = { std::move(info), std::move(value) };
            else
                entries.push_back({ std::move(info), std::move(value) });
            return true;
        }

        template<typename preset_value>
        [[nodiscard]] bool unregister_preset(preset_shelf<preset_value> preset_registry::* const side, const std::u8string_view id)
        {
            preset_registry& presets { registry() };
            const std::scoped_lock guard { presets.lock };
            return std::erase_if((presets.*side).app, [id](const auto& entry) { return entry.info.id == id; }) != 0;
        }
    }

    accent_list default_style_accents()
    {
        return generated::default_style_accent_list != nullptr ? list_from(*generated::default_style_accent_list) : accent_list {};
    }

    std::u8string_view preset_accent_label(const accent_definition& accent) noexcept
    {
        const auto label_in = [&accent](const preset_accents* const accents) -> std::u8string_view {
            if (accents == nullptr)
                return {};
            for (const preset_accent& item : accents->items)
            {
                if (item.id == accent.id && item.label.front().text == accent.label)
                    return text_in_language(item.label);
            }
            return {};
        };

        for (const style_preset_entry& entry : generated::style_presets)
        {
            if (entry.colors == nullptr)
                continue;
            if (const std::u8string_view label { label_in(entry.colors->accents) }; label.empty() == false)
                return label;
        }
        return label_in(generated::default_style_accent_list);
    }

    std::vector<style_preset_info> color_schemes()
    {
        return list_presets(&preset_registry::colors);
    }

    std::vector<style_preset_info> shape_styles()
    {
        return list_presets(&preset_registry::shapes);
    }

    std::shared_ptr<const ui_color_scheme> find_color_scheme(const std::u8string_view id)
    {
        return find_preset(&preset_registry::colors, id);
    }

    std::shared_ptr<const ui_shape_style> find_shape_style(const std::u8string_view id)
    {
        return find_preset(&preset_registry::shapes, id);
    }

    std::shared_ptr<const ui_style> style_preset(const std::u8string_view id)
    {
        const std::shared_ptr<const ui_color_scheme> colors { find_color_scheme(id) };
        const std::shared_ptr<const ui_shape_style> shape { find_shape_style(id) };
        if (colors == nullptr && shape == nullptr)
            return {};
        return std::make_shared<const ui_style>(compose_style(
            colors != nullptr ? *colors : *find_color_scheme(default_preset_id)
            , shape != nullptr ? *shape : *find_shape_style(default_preset_id)
        ));
    }

    std::shared_ptr<const ui_style> style_preset(const std::u8string_view color_id, const std::u8string_view shape_id)
    {
        const std::shared_ptr<const ui_color_scheme> colors { find_color_scheme(color_id) };
        const std::shared_ptr<const ui_shape_style> shape { find_shape_style(shape_id) };
        if (colors == nullptr || shape == nullptr)
            return {};
        return std::make_shared<const ui_style>(compose_style(*colors, *shape));
    }

    bool register_color_scheme(style_preset_info info, ui_color_scheme scheme)
    {
        if (usable_id(info.id) == false || built_in_id(info.id))
            return false;
        correct_accents(scheme);
        return register_preset(&preset_registry::colors, std::move(info), std::make_shared<const ui_color_scheme>(std::move(scheme)));
    }

    bool register_shape_style(style_preset_info info, ui_shape_style shape)
    {
        if (usable_id(info.id) == false || built_in_id(info.id))
            return false;
        return register_preset(&preset_registry::shapes, std::move(info), std::make_shared<const ui_shape_style>(std::move(shape)));
    }

    bool unregister_color_scheme(const std::u8string_view id)
    {
        return unregister_preset(&preset_registry::colors, id);
    }

    bool unregister_shape_style(const std::u8string_view id)
    {
        return unregister_preset(&preset_registry::shapes, id);
    }
}

#include "luil/theme/appearance.h"

namespace luil {
    bool appearance_overrides::empty() const noexcept
    {
        // 빈 색 id는 정의로 보지 않는다 (헤더의 약속).
        return theme.has_value() == false && (accent_id.has_value() == false || accent_id->empty());
    }

    appearance_settings apply_overrides(const appearance_settings& base, const appearance_overrides& overrides)
    {
        appearance_settings effective { base };
        if (overrides.theme.has_value())
            effective.theme = *overrides.theme;
        if (overrides.accent_id.has_value() && overrides.accent_id->empty() == false)
            effective.accent_id = *overrides.accent_id;
        return effective;
    }

    bool font_overrides::empty() const noexcept
    {
        return ui_family.has_value() == false && code_family.has_value() == false;
    }

    font_settings apply_overrides(const font_settings& base, const font_overrides& overrides)
    {
        font_settings effective { base };
        if (overrides.ui_family.has_value())
            effective.ui_family = *overrides.ui_family;
        if (overrides.code_family.has_value())
            effective.code_family = *overrides.code_family;
        return effective;
    }

    std::u8string_view theme_preference_name(const theme_preference preference) noexcept
    {
        switch (preference)
        {
        case theme_preference::light:
            return u8"light";
        case theme_preference::dark:
            return u8"dark";
        case theme_preference::system:
        default:
            return u8"system";
        }
    }

    bool parse_theme_preference(const std::u8string_view name, theme_preference& target) noexcept
    {
        if (name == u8"system")
        {
            target = theme_preference::system;
            return true;
        }
        if (name == u8"light")
        {
            target = theme_preference::light;
            return true;
        }
        if (name == u8"dark")
        {
            target = theme_preference::dark;
            return true;
        }
        return false;
    }
}

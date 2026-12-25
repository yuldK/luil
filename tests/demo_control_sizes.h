#pragma once

// 컨트롤이 큰 스타일(touch 크기)로 데모 페이지를 짓고, 스타일의 높이보다 낮은 자리에 선 컨트롤을 모은다.

#include "luil/theme/ui_style.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/check_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/combo_box_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/dropdown_element.h"
#include "luil/ui/split_button_element.h"
#include "luil/ui/ui_tree.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace demo_tests {
    [[nodiscard]] inline std::shared_ptr<const luil::ui_style> large_control_style()
    {
        luil::ui_style style { luil::default_ui_style() };
        style.metrics.controls = luil::touch_control_sizes(luil::control_platform::desktop);
        return std::make_shared<const luil::ui_style>(std::move(style));
    }

    // 컨트롤이 기본보다 큰 스타일들이다. 손가락 크기와, 글자까지 큰 '여유' 모양을 본다.
    [[nodiscard]] inline std::vector<std::shared_ptr<const luil::ui_style>> raised_control_styles()
    {
        std::vector<std::shared_ptr<const luil::ui_style>> styles { large_control_style() };
        // 프리셋 폴더를 바꾼 빌드에는 이 모양이 없을 수 있다.
        if (auto comfort { luil::style_preset(u8"default", u8"comfort") }; comfort != nullptr)
            styles.push_back(std::move(comfort));
        return styles;
    }

    inline void collect_short_controls(const luil::ui_element& element, const float height, std::vector<std::string>& found)
    {
        const bool control { dynamic_cast<const luil::text_button_element*>(&element) != nullptr
            || dynamic_cast<const luil::check_element*>(&element) != nullptr
            || dynamic_cast<const luil::choice_group_element*>(&element) != nullptr
            || dynamic_cast<const luil::combo_box_element*>(&element) != nullptr
            || dynamic_cast<const luil::date_field_element*>(&element) != nullptr
            || dynamic_cast<const luil::dropdown_element*>(&element) != nullptr
            || dynamic_cast<const luil::split_button_element*>(&element) != nullptr
            || dynamic_cast<const luil::text_input_element*>(&element) != nullptr
        };
        if (control && element.bounds().height + 0.5f < height)
        {
            const std::u8string& owner { element.id().owner };
            found.push_back(std::string { owner.begin(), owner.end() } + " kind " + std::to_string(static_cast<int>(element.id().kind))
                + " height " + std::to_string(element.bounds().height)
            );
        }
        for (const auto& child : element.children())
            collect_short_controls(*child, height, found);
    }

    // 페이지를 그 스타일로 놓고 낮은 컨트롤을 답한다. 비어 있으면 모두 제 높이로 선다.
    [[nodiscard]] inline std::vector<std::string> short_controls(std::unique_ptr<luil::ui_element> page, const std::shared_ptr<const luil::ui_style>& style)
    {
        const float height { style->metrics.controls.control_height };
        const luil::ui_tree tree { luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 1200.0f, 900.0f }, 1.0f, {}, style) };
        std::vector<std::string> found {};
        collect_short_controls(*tree.root(), height, found);
        return found;
    }
}

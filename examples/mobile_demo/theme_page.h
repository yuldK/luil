#pragma once

// 테마 페이지다: 테마 선호 셋, 색 테마, 모양 세트와 그 견본 줄, 키 컬러 견본.
// 고른 색 테마와 모양 세트는 스타일 하나로 엮어 셸이 tree와 popup에 싣는다. 선호와 키 컬러는 frame에 실려 가고 실제 팔레트 선택은 UI
// thread가 한다.

#include "luil/theme/appearance.h"
#include "luil/theme/ui_style.h"
#include "mobile_demo/common.h"

#include <memory>
#include <string>

namespace mobile_demo {
    // --- 이 페이지의 메시지 ---
    struct theme_intent
    {
        luil::theme_preference theme { luil::theme_preference::system };
    };

    struct accent_intent
    {
        std::u8string id {};
    };

    struct color_scheme_intent
    {
        std::u8string id {};
    };

    struct shape_style_intent
    {
        std::u8string id {};
    };

    // 견본 줄의 컨트롤을 눌렀다. 누른 횟수가 화면에 서서, 그림보다 넓은 누름 자리를 눈으로 확인한다.
    struct shape_sample_intent
    {
    };

    class theme_page
    {
    public:
        theme_page();
        bool handle(const luil::app_message& message);
        [[nodiscard]] page_content build(float width, float scale);

        // 셸이 frame에 싣는 유효 선호다.
        [[nodiscard]] const luil::appearance_settings& appearance() const noexcept
        {
            return appearance_;
        }

        // 고른 색 테마와 모양 세트의 스타일이다. 셸이 화면과 popup을 배치하고 tree에 싣는 것이 이것 하나다.
        [[nodiscard]] const std::shared_ptr<const luil::ui_style>& style() const noexcept
        {
            return style_;
        }

    private:
        // 색 테마와 모양 세트를 함께 고른다. 어느 한쪽이라도 모르는 id면 지금 것을 두고 거짓을 답한다.
        bool choose(const std::u8string& color_scheme, const std::u8string& shape_style);
        // 모양 세트가 정한 높이 그대로 선 단추·확인란·드롭다운이다.
        void add_shape_sample(page_column& column) const;

        luil::appearance_settings appearance_ {};
        std::u8string color_scheme_ {};
        std::u8string shape_style_ {};
        std::shared_ptr<const luil::ui_style> style_ {};
        int sample_presses_ { 0 };
    };
}

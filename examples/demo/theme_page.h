#pragma once

// 테마 페이지다: 테마 선호 셋, 색 테마와 모양 세트, 키 컬러.
// 테마 선호와 키 컬러는 frame에 실려 가고 실제 팔레트 선택은 UI thread가 한다. 색 테마와 모양 세트를 합친 스타일은 셸이
// 배치·tree·popup·보조 창에 싣는다 (`theme_page::style`).

#include "demo/common.h"
#include "luil/app/window_delegate.h"
#include "luil/theme/appearance.h"
#include "luil/theme/ui_style.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace demo {
    // --- 이 페이지의 메시지 ---
    struct theme_scroll_intent
    {
        float delta { 0.0f };
    };

    struct theme_intent
    {
        luil::theme_preference theme { luil::theme_preference::system };
    };

    struct accent_intent
    {
        std::u8string id {};
    };

    // 색 테마와 모양 세트는 따로 고른다. 값은 `luil::color_schemes()`·`luil::shape_styles()`의 id다.
    struct color_scheme_intent
    {
        std::u8string id {};
    };

    struct shape_style_intent
    {
        std::u8string id {};
    };

    // 앱이 자기 강조색(`app_accent_id`)을 목록에 더하거나 뺀다.
    struct app_accent_intent
    {
        bool added { false };
    };

    // 실행 중에 더해 보이는 앱 강조색의 id다.
    inline constexpr std::u8string_view app_accent_id { u8"demo-plum" };

    // 주 창의 배경 효과를 고른다. 셸이 frame에 싣는다 (`ui_frame::backdrop`).
    struct backdrop_intent
    {
        luil::window_backdrop backdrop { luil::window_backdrop::none };
    };

    // 라이브러리가 알린 배경 효과의 상태다 (`window_delegate::make_backdrop_message`).
    // 주 창과 견본 창이 같은 메시지로 온다. 어느 표면인지는 `report.surface`다.
    struct backdrop_report_intent
    {
        luil::backdrop_report report {};
    };

    // 견본 보조 창·견본 메뉴의 배경 효과를 고른다 (`ui_window::backdrop`·`ui_popup::backdrop`).
    struct sample_window_backdrop_intent
    {
        luil::window_backdrop backdrop { luil::window_backdrop::none };
    };

    struct sample_popup_backdrop_intent
    {
        luil::window_backdrop backdrop { luil::window_backdrop::none };
    };

    struct sample_window_toggle_intent
    {
        bool open { false };
    };

    struct sample_window_metrics_intent
    {
        float width { 0.0f };
        float height { 0.0f };
        float scale { 1.0f };
    };

    struct sample_menu_toggle_intent
    {
        bool open { false };
    };

    class theme_page
    {
    public:
        theme_page();

        bool handle(const luil::app_message& message);
        [[nodiscard]] std::unique_ptr<luil::ui_element> build(float width, float height, float scale);

        // 고른 색 테마·모양 세트·앱 강조색을 합친 스타일이다. 고른 값이 바뀔 때만 새로 짓는다. 셸은 이 포인터 하나를
        // 배치·tree·popup·보조 창에 싣는다.
        [[nodiscard]] const std::shared_ptr<const luil::ui_style>& style() const noexcept
        {
            return style_;
        }

        // 셸이 frame에 싣는 유효 선호다.
        [[nodiscard]] const luil::appearance_settings& appearance() const noexcept
        {
            return appearance_;
        }

        // 셸이 frame에 싣는 배경 효과다.
        [[nodiscard]] luil::window_backdrop backdrop() const noexcept
        {
            return backdrop_;
        }

        // 배경 효과를 고르고 시작한다 (`--backdrop=`).
        void set_backdrop(const luil::window_backdrop backdrop) noexcept
        {
            backdrop_ = backdrop;
        }

        // 효과를 건 견본 보조 창이다. 셸이 frame의 windows 목록에 싣는다.
        [[nodiscard]] std::vector<luil::ui_window> make_windows() const;
        // 효과를 건 견본 메뉴다. 이 페이지의 tree를 만든 뒤에 단다 — 메뉴 단추의 자리를 쓴다.
        [[nodiscard]] std::vector<luil::ui_popup> make_popups(float scale) const;
        // 페이지를 떠날 때 견본 메뉴를 닫는다.
        void close_popups() noexcept
        {
            sample_menu_open_ = false;
        }

        // 다음 실행에 되돌릴 설정이다 (테마 선호·키 컬러·색 테마·모양 세트·앱 강조색). 한 줄에 `이름=값` 하나다.
        // 배경 효과는 명령 줄 인자(`--backdrop=`)가 처음 값을 정해 싣지 않는다.
        [[nodiscard]] std::u8string settings_text() const;
        // `settings_text`를 되읽는다. 글이 망가졌거나 모르는 값이면 그 줄만 버리고 지금 값을 둔다.
        void restore_settings(std::u8string_view text);

    private:
        [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_sample_tree() const;
        void compose_style();

        luil::appearance_settings appearance_ {};
        std::u8string color_scheme_ { u8"default" };
        std::u8string shape_style_ { u8"default" };
        bool app_accent_added_ { false };
        std::shared_ptr<const luil::ui_style> style_ {};
        luil::window_backdrop backdrop_ { luil::window_backdrop::none };
        // 마지막으로 알린 상태다. 알림이 오기 전에는 비어 있다.
        std::optional<luil::backdrop_report> report_ {};
        // 견본 창·견본 메뉴다. 견본 창의 상태 보고도 따로 든다 (popup은 알리지 않는다).
        luil::window_backdrop sample_window_backdrop_ { luil::window_backdrop::acrylic };
        luil::window_backdrop sample_popup_backdrop_ { luil::window_backdrop::acrylic };
        bool sample_window_open_ { false };
        bool sample_menu_open_ { false };
        sample_window_metrics_intent sample_metrics_ {};
        std::optional<luil::backdrop_report> sample_report_ {};
        // 견본 메뉴가 붙는 단추다. 이번 frame의 tree가 소유하며 `build`가 다시 잡는다.
        const luil::ui_element* sample_menu_button_ { nullptr };
        float scroll_ { 0.0f };
    };
}

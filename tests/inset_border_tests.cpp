#include "luil/theme/ui_theme.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/dropdown_element.h"
#include "luil/ui/group_element.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/ui_tree.h"

#include "raster_probe.h"

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// 입력 칸의 테는 상자 **안에** 든다 (`draw_inset_border`).
// 가운데에 그린 획은 가장자리 바깥 픽셀에 반이 번져 이웃의 자리를 물들이고 배율 1·1.25·1.5에서 흐린 두 줄이 된다.
namespace {
    struct bordered
    {
        const char* name {};
        std::function<std::unique_ptr<luil::ui_element>()> make {};
        // 테 안쪽이 입력 바탕인가 (group은 바탕을 칠하지 않는다).
        bool filled { true };
    };

    [[nodiscard]] std::vector<bordered> controls()
    {
        return {
            { "text_input", [] { return std::make_unique<luil::text_input_element>(luil::ui_element_id { luil::application_element_kind(1), u8"name" }, luil::text_input_view {}, luil::text_input_config {}); } },
            { "dropdown", [] { return std::make_unique<luil::dropdown_element>(luil::dropdown_config { .owner = u8"size" }); } },
            { "text_area", [] { return std::make_unique<luil::text_area_element>(luil::ui_element_id { luil::application_element_kind(2), u8"memo" }, luil::text_input_view {}, luil::text_area_config {}); } },
            { "date_field", [] { return std::make_unique<luil::date_field_element>(luil::date_field_config { .owner = u8"due" }); } },
            { "color_field", [] { return std::make_unique<luil::color_field_element>(luil::color_field_config { .owner = u8"tint" }); } },
            { "group", [] { return std::make_unique<luil::group_element>(luil::group_config { .owner = u8"advanced" }); }, false },
        };
    }
}

TEST_CASE("Input borders stay inside their box at every scale", "[ui][raster][inset-border]")
{
    const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
    // 상자는 물리 픽셀 (8, 8)에서 160×32다. 바깥 한 픽셀은 바탕 그대로, 안쪽 첫 픽셀은 테다.
    constexpr int left { 8 };
    constexpr int top { 8 };
    constexpr int width { 160 };
    constexpr int height { 32 };
    for (const bordered& control : controls())
    {
        for (const float scale : { 1.0f, 1.25f, 1.5f, 2.0f })
        {
            INFO(control.name << " at scale " << scale);
            const luil::ui_tree tree { luil::make_arranged_tree(control.make(), { float(left), float(top), float(width), float(height) }, scale) };
            luil::testing::raster_frame frame { 200, 60, palette, scale };
            frame.draw(tree, {});

            const int middle_x { left + 40 };
            const int middle_y { top + height / 2 };
            const auto is_border = [&](const luil::ui_color pixel) {
                return pixel != palette.window_background && (control.filled == false || pixel != palette.input_background);
            };
            // 위·왼쪽·아래·오른쪽 가장자리.
            CHECK(frame.pixel_at(middle_x, top - 1) == palette.window_background);
            CHECK(is_border(frame.pixel_at(middle_x, top)));
            CHECK(frame.pixel_at(left - 1, middle_y) == palette.window_background);
            CHECK(is_border(frame.pixel_at(left, middle_y)));
            // group의 높이는 머리글과 내용이 정한다 (slot을 다 쓰지 않는다). 아래·오른쪽은 입력 칸만 본다.
            if (control.filled == false)
                continue;
            CHECK(frame.pixel_at(middle_x, top + height) == palette.window_background);
            CHECK(is_border(frame.pixel_at(middle_x, top + height - 1)));
            CHECK(frame.pixel_at(left + width, middle_y) == palette.window_background);
            CHECK(is_border(frame.pixel_at(left + width - 1, middle_y)));
        }
    }
}

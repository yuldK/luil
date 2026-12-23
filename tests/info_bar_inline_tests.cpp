#include "desktop_controls.h"

#include "luil/ui/info_bar_element.h"

#include "luil/ui/app_message.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/text_block.h"
#include "luil/ui/ui_element.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <limits>
#include <memory>
#include <string>
#include <string_view>

namespace {
    using luil_test::desktop_metrics;

    // 코드포인트마다 글자 크기의 절반 폭이다 (12px 글이면 6px). 굵기와 무관하다.
    [[nodiscard]] float half_size_width(const std::u8string_view text, const float pixel_size)
    {
        return static_cast<float>(text.size()) * pixel_size / 2.0f;
    }

    const luil::text_measurer half_size_measurer { half_size_width };

    [[nodiscard]] luil::measure_context context_at(const float scale)
    {
        return luil::measure_context { .scale = scale, .measurer = &half_size_measurer, .metrics = &desktop_metrics() };
    }

    struct retry_intent
    {
    };

    struct dismiss_intent
    {
    };

    const luil::ui_element_id close_id { luil::ui_element_kind::info_bar_close, u8"sync" };
    const luil::ui_element_id action_id { luil::ui_element_kind::info_bar_action, u8"sync" };

    [[nodiscard]] float line_height()
    {
        return luil::text_block_line_height(luil::text_block_style { .font = { .size = 12.0f } });
    }

    // 닫기가 있는 한 줄 막대다. 글 폭은 폭에서 78(앞 38 + 뒤 8 + 24 + 8)을 뺀 값이다.
    //  - 제목 "Saved"는 30, 본문 "aaaa bbbb"는 54다.
    [[nodiscard]] luil::info_bar_config inline_bar()
    {
        luil::info_bar_config config {};
        config.owner = u8"sync";
        config.title = u8"Saved";
        config.message = u8"aaaa bbbb";
        config.close = luil::make_message_action(dismiss_intent {});
        config.layout = luil::info_bar_layout::inline_text;
        config.minimum_height = 32.0f;
        return config;
    }

    [[nodiscard]] const luil::ui_element& child_of(const luil::info_bar_element& bar, const luil::ui_element_id& id)
    {
        const luil::ui_element* found { nullptr };
        for (const std::unique_ptr<luil::ui_element>& child : bar.children())
            if (child->id() == id)
                found = child.get();
        REQUIRE(found != nullptr);
        return *found;
    }
}

TEST_CASE("An inline info bar is one line high at its chosen minimum height", "[ui][info-bar][info-bar-inline]")
{
    const luil::measure_context context { context_at(1.0f) };
    const luil::info_bar_size size { luil::info_bar_element::measure(inline_bar(), context, 400.0f) };
    REQUIRE(size.height == Catch::Approx(32.0f));
    REQUIRE(size.action_below == false);
    // 제목은 원하는 폭이고 본문은 제목 뒤 6을 띄운 나머지다.
    REQUIRE(size.title_width == Catch::Approx(30.0f));
    REQUIRE(size.message_width == Catch::Approx(400.0f - 78.0f - 30.0f - 6.0f));

    // 본문이 길어도, 줄 수 제한을 주어도 줄을 바꾸지 않는다.
    luil::info_bar_config wordy { inline_bar() };
    wordy.message = u8"aaaa bbbb cccc dddd eeee ffff gggg hhhh iiii jjjj kkkk llll mmmm nnnn oooo pppp";
    wordy.max_lines = 3;
    REQUIRE(luil::info_bar_element::measure(wordy, context, 200.0f).height == Catch::Approx(32.0f));

    // 같은 글을 쌓으면 제목과 본문이 두 줄이다.
    luil::info_bar_config stacked { inline_bar() };
    stacked.layout = luil::info_bar_layout::stacked;
    REQUIRE(luil::info_bar_element::measure(stacked, context, 400.0f).height == Catch::Approx(2.0f * 6.5f + 2.0f * line_height()).margin(0.01f));
    REQUIRE(luil::info_bar_element::measure(stacked, context, 400.0f).title_width == 0.0f);
    REQUIRE(luil::info_bar_element::measure(stacked, context, 400.0f).message_width == 0.0f);
}

TEST_CASE("An inline info bar centers its close button and keeps the bar at 32", "[ui][info-bar][info-bar-inline]")
{
    luil::info_bar_element bar { inline_bar() };
    bar.arrange(luil::arrange_context { .slot = { 10.0f, 20.0f, 400.0f, 32.0f }, .scale = 1.0f, .measurer = &half_size_measurer });
    const luil::rect_f close { child_of(bar, close_id).bounds() };
    REQUIRE(close.height == 24.0f);
    // 첫 줄 가운데가 막대 가운데다 (위 여백 6.5 + 한 줄 19의 절반).
    REQUIRE(close.y + close.height / 2.0f == Catch::Approx(20.0f + 16.0f));
    REQUIRE(close.y >= 20.0f);
    REQUIRE(close.y + close.height <= 20.0f + 32.0f);
}

TEST_CASE("An inline info bar elides the message before the title", "[ui][info-bar][info-bar-inline]")
{
    const luil::measure_context context { context_at(1.0f) };
    const luil::info_bar_config config { inline_bar() };
    // 글 폭 100: 제목 30, 본문 64 (원하는 54보다 넓어 다 선다).
    REQUIRE(luil::info_bar_element::measure(config, context, 78.0f + 100.0f).title_width == Catch::Approx(30.0f));
    REQUIRE(luil::info_bar_element::measure(config, context, 78.0f + 100.0f).message_width == Catch::Approx(64.0f));
    // 글 폭 50: 본문만 14로 준다. 제목은 그대로다.
    REQUIRE(luil::info_bar_element::measure(config, context, 78.0f + 50.0f).title_width == Catch::Approx(30.0f));
    REQUIRE(luil::info_bar_element::measure(config, context, 78.0f + 50.0f).message_width == Catch::Approx(14.0f));
    // 글 폭 36: 본문이 사라진다. 제목은 아직 다 선다.
    REQUIRE(luil::info_bar_element::measure(config, context, 78.0f + 36.0f).title_width == Catch::Approx(30.0f));
    REQUIRE(luil::info_bar_element::measure(config, context, 78.0f + 36.0f).message_width == 0.0f);
    // 글 폭 20: 그제야 제목이 준다.
    REQUIRE(luil::info_bar_element::measure(config, context, 78.0f + 20.0f).title_width == Catch::Approx(20.0f));
    REQUIRE(luil::info_bar_element::measure(config, context, 78.0f + 20.0f).message_width == 0.0f);

    // 제목이 없으면 본문이 글 폭 전체를 쓴다.
    luil::info_bar_config untitled { inline_bar() };
    untitled.title.clear();
    REQUIRE(luil::info_bar_element::measure(untitled, context, 78.0f + 50.0f).title_width == 0.0f);
    REQUIRE(luil::info_bar_element::measure(untitled, context, 78.0f + 50.0f).message_width == Catch::Approx(50.0f));
}

TEST_CASE("An inline info bar keeps the side action rule", "[ui][info-bar][info-bar-inline]")
{
    const luil::measure_context context { context_at(1.0f) };
    luil::info_bar_config config { inline_bar() };
    config.action_label = u8"Retry";
    config.action = luil::make_message_action(retry_intent {});

    // 옆에 선 동작 단추(28)가 첫 줄에 서므로 막대는 28 + 4 + 4 = 36보다 낮아지지 않는다.
    const luil::info_bar_size beside { luil::info_bar_element::measure(config, context, 350.0f) };
    REQUIRE(beside.action_below == false);
    REQUIRE(beside.height == Catch::Approx(36.0f));
    // 단추 몫(8 + 64)을 뺀 글 폭에서 제목과 본문을 나눈다.
    REQUIRE(beside.message_width == Catch::Approx(350.0f - 150.0f - 30.0f - 6.0f));

    // 글 폭이 200 아래로 가면 단추가 글 아래 줄로 간다 (쌓는 배치와 같은 경계).
    const luil::info_bar_size below { luil::info_bar_element::measure(config, context, 349.0f) };
    REQUIRE(below.action_below);
    REQUIRE(below.height == Catch::Approx(2.0f * 6.5f + line_height() + 8.0f + luil::text_button_height));

    // 단추가 24이면 32 막대에 선다.
    config.control_size = 24.0f;
    REQUIRE(luil::info_bar_element::measure(config, context, 350.0f).height == Catch::Approx(32.0f));
    luil::info_bar_element bar { config };
    bar.arrange(luil::arrange_context { .slot = { 0.0f, 0.0f, 350.0f, 32.0f }, .scale = 1.0f, .measurer = &half_size_measurer });
    const luil::rect_f action { child_of(bar, action_id).bounds() };
    REQUIRE(action.y + action.height / 2.0f == Catch::Approx(16.0f));
}

TEST_CASE("An info bar minimum height is trimmed to the first row and the small padding floor", "[ui][info-bar][info-bar-inline]")
{
    const luil::measure_context context { context_at(1.0f) };
    luil::info_bar_config bare {};
    bare.owner = u8"sync";
    bare.title = u8"Saved";
    bare.layout = luil::info_bar_layout::inline_text;

    // 첫 줄에 글만 있으면 한 줄 높이 + 4 + 4가 바닥이다.
    bare.minimum_height = 10.0f;
    REQUIRE(luil::info_bar_element::measure(bare, context, 400.0f).height == Catch::Approx(line_height() + 8.0f));
    bare.minimum_height = line_height() + 8.0f;
    REQUIRE(luil::info_bar_element::measure(bare, context, 400.0f).height == Catch::Approx(line_height() + 8.0f));
    // 닫기(24)가 서면 32가 바닥이다.
    luil::info_bar_config closing { bare };
    closing.close = luil::make_message_action(dismiss_intent {});
    closing.minimum_height = 20.0f;
    REQUIRE(luil::info_bar_element::measure(closing, context, 400.0f).height == Catch::Approx(32.0f));
    // 기본보다 높게도 정한다.
    bare.minimum_height = 56.0f;
    REQUIRE(luil::info_bar_element::measure(bare, context, 400.0f).height == Catch::Approx(56.0f));
    // 0·음수·NaN은 정하지 않은 것이다 (기본 40).
    for (const float unset : { 0.0f, -5.0f, std::numeric_limits<float>::quiet_NaN() })
    {
        bare.minimum_height = unset;
        REQUIRE(luil::info_bar_element::measure(bare, context, 400.0f).height == Catch::Approx(luil::info_bar_minimum_height));
    }
    // control_size가 더 크면 그것을 따른다.
    closing.minimum_height = 32.0f;
    closing.control_size = 44.0f;
    REQUIRE(luil::info_bar_element::measure(closing, context, 400.0f).height == Catch::Approx(44.0f + 8.0f));
}

TEST_CASE("An inline info bar reads the same name as a stacked one", "[ui][info-bar][info-bar-inline][access]")
{
    luil::info_bar_config config { inline_bar() };
    config.severity = luil::ui_severity::success;
    const luil::info_bar_element bar { config };
    REQUIRE(bar.accessibility().role == luil::access_role::alert);
    REQUIRE(bar.accessibility().name == u8"성공 Saved aaaa bbbb");
}

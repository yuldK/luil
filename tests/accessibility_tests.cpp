#include "luil/ui/accessibility.h"

#include "luil/ui/app_message.h"
#include "luil/ui/badge_element.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/check_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/dropdown_element.h"
#include "luil/ui/glyph_element.h"
#include "luil/ui/group_element.h"
#include "luil/ui/grouped_list_element.h"
#include "luil/ui/image_element.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/label_element.h"
#include "luil/ui/list_element.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/modal_host_element.h"
#include "luil/ui/progress_element.h"
#include "luil/ui/rating_element.h"
#include "luil/ui/scroll_area_element.h"
#include "luil/ui/scrollbar_element.h"
#include "luil/ui/slider_element.h"
#include "luil/ui/split_button_element.h"
#include "luil/ui/split_handle_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/tab_bar_element.h"
#include "luil/ui/teaching_tip_element.h"
#include "luil/ui/toast_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include "chrono_string_maker.h"
#include "text_languages_guard.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
    // 기반 클래스 계약만 검증하는 최소 element다.
    // 자식 전부에게 자기 slot을 그대로 주므로 좌표 질의 test가 겹친 요소의
    // 위아래를 볼 수 있다.
    class test_panel final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

        void add(std::unique_ptr<ui_element> child)
        {
            add_child(std::move(child));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            for (const std::unique_ptr<ui_element>& child : children())
                child->arrange(context);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    // 자식을 정해진 자리에 그대로 두는 판이다.
    // 겹침을 만들 수 있어야 "얼마나 가려졌나"를 볼 수 있다 — `test_panel`은
    // 자식 전부에게 같은 slot을 주므로 절반만 덮인 자리를 지을 수 없다.
    class test_canvas final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

        void add(std::unique_ptr<ui_element> child, const luil::rect_f& box)
        {
            boxes_.push_back(box);
            add_child(std::move(child));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            std::size_t index { 0u };
            for (const std::unique_ptr<ui_element>& child : children())
            {
                child->arrange(context.for_child(boxes_[index]));
                ++index;
            }
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

    private:
        std::vector<luil::rect_f> boxes_ {};
    };

    luil::ui_action noop_action()
    {
        return [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; };
    }

    // test 정의 kind다.
    // 앱이 자기 kind를 정의하는 것과 같은 경로다.
    constexpr luil::ui_element_kind kind_panel { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_item { luil::application_element_kind(1) };

    // 실행이 실제로 나갔는지는 알아볼 수 있는 메시지로 본다.
    struct access_intent
    {
        std::u8string tag {};
    };

    struct access_delta_intent
    {
        float delta { 0.0f };
    };

    // 절대 값·절대 상태를 나르는 메시지다 (델타·토글은 오래된 발행본
    // 기준으로 겹쳐 쌓이므로 접근 실행은 목표를 그대로 싣는다).
    struct access_value_intent
    {
        float value { 0.0f };
    };

    struct access_state_intent
    {
        std::u8string tag {};
        bool state { false };
    };

    luil::ui_action tagged_action(std::u8string tag)
    {
        return [tag = std::move(tag)](const luil::ui_action_context&) -> std::vector<luil::input_action> { return { luil::make_app_action(access_intent { tag }) }; };
    }

    // 계획이 낸 액션 하나의 표식이다 (없거나 모양이 다르면 그 자리에서 실패한다).
    [[nodiscard]] std::u8string tag_of(const std::optional<std::vector<luil::input_action>>& planned)
    {
        REQUIRE(planned.has_value());
        REQUIRE(planned->size() == 1u);
        const auto* const message { std::get_if<luil::app_message>(&planned->front()) };
        REQUIRE(message != nullptr);
        const auto* const intent { message->get<access_intent>() };
        REQUIRE(intent != nullptr);
        return intent->tag;
    }

    [[nodiscard]] float value_of(const std::optional<std::vector<luil::input_action>>& planned)
    {
        REQUIRE(planned.has_value());
        REQUIRE(planned->size() == 1u);
        const auto* const message { std::get_if<luil::app_message>(&planned->front()) };
        REQUIRE(message != nullptr);
        const auto* const intent { message->get<access_value_intent>() };
        REQUIRE(intent != nullptr);
        return intent->value;
    }

    // 흘리기 메시지 하나가 나른 변화량이다 (없거나 모양이 다르면 그 자리에서 실패한다).
    [[nodiscard]] float delta_of(const std::vector<luil::input_action>& actions)
    {
        REQUIRE(actions.size() == 1u);
        const auto* const message { std::get_if<luil::app_message>(&actions.front()) };
        REQUIRE(message != nullptr);
        const auto* const intent { message->get<access_delta_intent>() };
        REQUIRE(intent != nullptr);
        return intent->delta;
    }

    [[nodiscard]] access_state_intent state_of(const std::optional<std::vector<luil::input_action>>& planned)
    {
        REQUIRE(planned.has_value());
        REQUIRE(planned->size() == 1u);
        const auto* const message { std::get_if<luil::app_message>(&planned->front()) };
        REQUIRE(message != nullptr);
        const auto* const intent { message->get<access_state_intent>() };
        REQUIRE(intent != nullptr);
        return *intent;
    }

    // "내 것이지만 할 일이 없다"의 답이다 (이미 그 상태다).
    void require_nothing_to_do(const std::optional<std::vector<luil::input_action>>& planned)
    {
        REQUIRE(planned.has_value());
        REQUIRE(planned->empty());
    }

    std::unique_ptr<luil::label_element> make_note(const std::u8string_view owner, const std::u8string_view text)
    {
        luil::label_config config {};
        config.text = std::u8string { text };
        return std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, std::u8string { owner } }, std::move(config));
    }
}

TEST_CASE("A text button reads as a button named by its text", "[ui][access]")
{
    const luil::text_button_element button { luil::ui_element_id { kind_item, u8"confirm" }, { .text = u8"확인" } };
    const luil::access_info info { button.accessibility() };
    REQUIRE(info.role == luil::access_role::button);
    REQUIRE(info.name == u8"확인");

    const luil::text_button_element link { luil::ui_element_id { kind_item, u8"docs" }, { .text = u8"자세히", .visual = luil::text_button_visual::link } };
    REQUIRE(link.accessibility().role == luil::access_role::link);
}

TEST_CASE("A check control reads its style, label, and state", "[ui][access]")
{
    const luil::check_element box { { .owner = u8"alerts", .label = u8"알림", .checked = true, .toggle = noop_action() } };
    const luil::access_info info { box.accessibility() };
    REQUIRE(info.role == luil::access_role::check_box);
    REQUIRE(info.name == u8"알림");
    REQUIRE(info.checked == true);

    // 라디오만 켬/끔이 아니라 고르기다 — Toggle이 아니라 SelectionItem으로 선다.
    const luil::check_element radio { { .owner = u8"pick", .style = luil::check_style::radio, .label = u8"하나", .checked = false } };
    REQUIRE(radio.accessibility().role == luil::access_role::radio_button);
    REQUIRE(radio.accessibility().selected == false);
    REQUIRE(radio.accessibility().checked.has_value() == false);

    const luil::check_element flip { { .owner = u8"dark", .style = luil::check_style::toggle_switch, .label = u8"어두운 테마" } };
    REQUIRE(flip.accessibility().role == luil::access_role::toggle_switch);

    // 라벨이 밖에 있는 칸(표 안)은 tooltip이 이름을 대신한다.
    luil::check_element bare { { .owner = u8"row", .checked = true } };
    bare.set_tooltip(u8"이 행을 포함한다");
    REQUIRE(bare.accessibility().name == u8"이 행을 포함한다");
    bare.set_access_name(u8"행 포함");
    REQUIRE(bare.accessibility().name == u8"행 포함");

    // 적힌 라벨이 있으면 그 글이 이름이다. 앱이 이름을 달았으면 그것이 라벨보다 앞선다.
    luil::check_element labeled { { .owner = u8"labeled", .label = u8"알림" } };
    REQUIRE(labeled.accessibility().name == u8"알림");
    labeled.set_access_name(u8"다른 이름");
    REQUIRE(labeled.accessibility().name == u8"다른 이름");
}

TEST_CASE("A slider reads its range and clamped value", "[ui][access]")
{
    const luil::slider_element slider { luil::ui_element_id { kind_item, u8"volume" }, { .minimum = 0.0f, .maximum = 10.0f, .value = 25.0f } };
    const luil::access_info info { slider.accessibility() };
    REQUIRE(info.role == luil::access_role::slider);
    REQUIRE(info.range.has_value());
    REQUIRE(info.range->minimum == 0.0f);
    REQUIRE(info.range->maximum == 10.0f);
    // 범위 밖 값은 그리기와 같은 함수로 잘린다.
    REQUIRE(info.range->value == 10.0f);
}

TEST_CASE("A slider and a scrollbar leave the announced step and page at zero", "[ui][access]")
{
    // 걸음을 알리는 것은 값이 이산인 요소뿐이다. 델타로 움직이는 막대는 0을 알려 UIA의 SmallChange·LargeChange가 지금처럼 0이다.
    const luil::slider_element slider { luil::ui_element_id { kind_item, u8"volume" }, { .minimum = 0.0f, .maximum = 10.0f, .value = 3.0f } };
    REQUIRE(slider.accessibility().range->step == 0.0f);
    REQUIRE(slider.accessibility().range->page == 0.0f);
    const luil::scrollbar_element bar { luil::ui_element_id { kind_item, u8"log" }, { .content_height = 400.0f, .viewport_height = 100.0f, .scroll_offset = 50.0f } };
    REQUIRE(bar.accessibility().range->step == 0.0f);
    REQUIRE(bar.accessibility().range->page == 0.0f);
    const luil::progress_element progress { luil::ui_element_id { kind_item, u8"load" }, { .value = 0.5f } };
    REQUIRE(progress.accessibility().range->step == 0.0f);
    REQUIRE(progress.accessibility().range->page == 0.0f);

    // 같은 범위라도 걸음이 다르면 다른 정보다 (변화 알림이 걸음의 변화도 본다).
    REQUIRE((luil::access_range { 0.0f, 5.0f, 3.0f } == luil::access_range { 0.0f, 5.0f, 3.0f, 1.0f, 1.0f }) == false);
}

TEST_CASE("A rating is one slider node in the access tree whose cells fold away", "[ui][access][rating]")
{
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    luil::rating_config config {};
    config.owner = u8"review";
    config.value = 3.0f;
    config.change_to = [](const float value) { return luil::make_app_action(access_value_intent { value }); };
    root->add(std::make_unique<luil::rating_element>(std::move(config)));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };

    const luil::access_snapshot snapshot { luil::make_access_snapshot(tree) };
    REQUIRE(snapshot.entries.size() == 1u);
    REQUIRE(snapshot.entries[0].id == luil::ui_element_id { luil::ui_element_kind::rating, u8"review" });
    REQUIRE(snapshot.entries[0].info.role == luil::access_role::slider);
    REQUIRE(snapshot.entries[0].info.range == luil::access_range { 0.0f, 5.0f, 3.0f, 1.0f, 1.0f });
    REQUIRE(snapshot.entries[0].info.value == u8"3 / 5");
}

namespace {
    struct access_color_intent
    {
        luil::hsv_color value {};
    };

    [[nodiscard]] luil::color_picker_config access_picker_config()
    {
        luil::color_picker_config config {};
        config.owner = u8"paint";
        config.value = { 225.0f, 0.4f, 0.8f, 0.5f };
        config.alpha = true;
        config.change_to = [](const luil::hsv_color value) { return luil::make_app_action(access_color_intent { value }); };
        config.hex = luil::color_picker_hex { .id = { kind_item, u8"paint-hex" }, .value = { .text = u8"#7A8FCC80" } };
        config.presets = { { luil::make_ui_color(255, 0, 0), u8"red" }, { luil::make_ui_color(0, 0, 255), u8"" } };
        return config;
    }

    [[nodiscard]] std::u8string paint_part(const std::u8string_view name)
    {
        std::u8string owner { u8"paint" };
        owner += u8'\u001f';
        owner += name;
        return owner;
    }
}

TEST_CASE("A color picker is a group over the plane, the bars, the hex field and the preset buttons", "[ui][access][color-picker]")
{
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(std::make_unique<luil::color_picker_element>(access_picker_config()));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 300.0f, 400.0f }, 1.0f) };

    // 견본은 root가 그리고 노드가 아니다. 견본 칸 줄은 구조라 접힌다.
    const luil::access_snapshot snapshot { luil::make_access_snapshot(tree) };
    const luil::ui_element_id picker { luil::ui_element_kind::color_picker, u8"paint" };
    REQUIRE(snapshot.entries.size() == 7u);
    REQUIRE(snapshot.entries[0].id == picker);
    REQUIRE(snapshot.entries[0].info.role == luil::access_role::group);
    REQUIRE(snapshot.entries[0].info.name == u8"색");
    // 값 글은 16진 글이다. 225도·40%·80%·50%는 #7A8FCC80이다.
    REQUIRE(snapshot.entries[0].info.value == u8"#7A8FCC80");
    const luil::ui_element_id expected[] {
        { luil::ui_element_kind::color_picker_plane, paint_part(u8"plane") }, { luil::ui_element_kind::color_picker_bar, paint_part(u8"hue") },
        { luil::ui_element_kind::color_picker_bar, paint_part(u8"alpha") }, { kind_item, u8"paint-hex" },
        { luil::ui_element_kind::color_picker_preset, paint_part(u8"1") }, { luil::ui_element_kind::color_picker_preset, paint_part(u8"2") }
    };
    for (std::size_t index { 0 }; index < std::size(expected); ++index)
    {
        REQUIRE(snapshot.entries[index + 1u].id == expected[index]);
        REQUIRE(snapshot.entries[index + 1u].parent == picker);
    }

    // 판은 두 값을 글로만 알린다. 범위가 없다.
    const luil::access_info& plane { snapshot.entries[1].info };
    REQUIRE(plane.role == luil::access_role::slider);
    REQUIRE(plane.name == u8"채도와 명도");
    REQUIRE(plane.value == u8"채도 40%, 명도 80%");
    REQUIRE(plane.range.has_value() == false);
    // 막대는 범위와 걸음을 알린다.
    REQUIRE(snapshot.entries[2].info.name == u8"색상");
    REQUIRE(snapshot.entries[2].info.range == luil::access_range { 0.0f, 360.0f, 225.0f, 1.0f, 10.0f });
    REQUIRE(snapshot.entries[3].info.name == u8"불투명도");
    REQUIRE(snapshot.entries[3].info.range == luil::access_range { 0.0f, 100.0f, 50.0f, 1.0f, 10.0f });
    REQUIRE(snapshot.entries[4].info.role == luil::access_role::edit);
    REQUIRE(snapshot.entries[4].info.name == u8"16진 색");
    REQUIRE(snapshot.entries[5].info == luil::access_info { .role = luil::access_role::button, .name = u8"red", .help = u8"red" });
    REQUIRE(snapshot.entries[6].info.name == u8"#0000FFFF");
}

TEST_CASE("Setting a bar value changes only that channel and the same value does nothing", "[ui][access][color-picker]")
{
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(std::make_unique<luil::color_picker_element>(access_picker_config()));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 300.0f, 400.0f }, 1.0f) };
    const auto value_of = [](const std::optional<std::vector<luil::input_action>>& actions) {
        REQUIRE(actions.has_value());
        REQUIRE(actions->size() == 1u);
        const auto* const message { std::get_if<luil::app_message>(&actions->front()) };
        REQUIRE(message != nullptr);
        REQUIRE(message->get<access_color_intent>() != nullptr);
        return message->get<access_color_intent>()->value;
    };
    const luil::ui_element* const hue { tree.find({ luil::ui_element_kind::color_picker_bar, paint_part(u8"hue") }) };
    const luil::ui_element* const alpha { tree.find({ luil::ui_element_kind::color_picker_bar, paint_part(u8"alpha") }) };
    REQUIRE(hue != nullptr);
    REQUIRE(alpha != nullptr);
    REQUIRE(value_of(hue->access_actions({ luil::access_command::set_value, 90.0f })) == luil::hsv_color { 90.0f, 0.4f, 0.8f, 0.5f });
    REQUIRE(value_of(alpha->access_actions({ luil::access_command::set_value, 25.0f })) == luil::hsv_color { 225.0f, 0.4f, 0.8f, 0.25f });
    // 같은 값이면 할 일이 없다.
    REQUIRE(hue->access_actions({ luil::access_command::set_value, 225.0f })->empty());
    REQUIRE(alpha->access_actions({ luil::access_command::set_value, 50.0f })->empty());
    // 판은 값 정하기를 받지 않는다 (범위가 없다).
    const luil::ui_element* const plane { tree.find(luil::color_picker_element::plane_id(u8"paint")) };
    REQUIRE(plane != nullptr);
    REQUIRE(plane->access_actions({ luil::access_command::set_value, 10.0f }).has_value() == false);
}

TEST_CASE("A scrollbar reads how far it can scroll", "[ui][access]")
{
    const luil::scrollbar_element bar { luil::ui_element_id { kind_item, u8"log" }, { .content_height = 400.0f, .viewport_height = 100.0f, .scroll_offset = 50.0f } };
    const luil::access_info info { bar.accessibility() };
    REQUIRE(info.role == luil::access_role::scroll_bar);
    REQUIRE(info.range.has_value());
    REQUIRE(info.range->maximum == 300.0f);
    REQUIRE(info.range->value == 50.0f);

    // 내용이 창보다 짧으면 흘릴 것이 없다.
    const luil::scrollbar_element still { luil::ui_element_id { kind_item, u8"short" }, { .content_height = 50.0f, .viewport_height = 100.0f, .scroll_offset = 30.0f } };
    REQUIRE(still.accessibility().range->maximum == 0.0f);
    REQUIRE(still.accessibility().range->value == 0.0f);
}

TEST_CASE("A progress bar reads a read-only range and a split handle reads none", "[ui][access]")
{
    const luil::progress_element progress { luil::ui_element_id { kind_item, u8"load" }, { .value = 1.4f } };
    const luil::access_info info { progress.accessibility() };
    REQUIRE(info.role == luil::access_role::progress);
    REQUIRE(info.range.has_value());
    REQUIRE(info.range->value == 1.0f);

    // 손잡이는 자기 범위를 모른다 — Home/End를 흘려보내는 것과 같은 이유다.
    const luil::split_handle_element handle { luil::ui_element_id { kind_item, u8"split" }, {} };
    REQUIRE(handle.accessibility().role == luil::access_role::handle);
    REQUIRE(handle.accessibility().range.has_value() == false);
}

TEST_CASE("A dropdown reads placeholder, current value, and open state", "[ui][access]")
{
    const luil::dropdown_element dropdown { { .owner = u8"drink", .text = u8"라떼", .placeholder = u8"음료", .open = true, .toggle = noop_action() } };
    const luil::access_info info { dropdown.accessibility() };
    REQUIRE(info.role == luil::access_role::combo_box);
    REQUIRE(info.name == u8"음료");
    REQUIRE(info.value == u8"라떼");
    REQUIRE(info.expanded == true);
}

TEST_CASE("A text input reads its committed text, not the composition", "[ui][access]")
{
    luil::text_input_view view {};
    view.text = u8"메모";
    view.composing = true;
    view.composition_text = u8"메모ㅅ";
    const luil::text_input_element input { luil::ui_element_id { kind_item, u8"note" }, view, { .placeholder = u8"메모를 적는 칸" } };
    const luil::access_info info { input.accessibility() };
    REQUIRE(info.role == luil::access_role::edit);
    REQUIRE(info.name == u8"메모를 적는 칸");
    REQUIRE(info.value == u8"메모");

    // 편집 상태(`text_input`)는 조합 문서도 함께 내준다 — Text pattern이 화면에
    // 보이는 그대로를 읽는 근거다 (확정 글은 그대로 남는다).
    const std::optional<luil::text_input_snapshot> snapshot { input.text_input() };
    REQUIRE(snapshot.has_value());
    REQUIRE(snapshot->text == u8"메모");
    REQUIRE(snapshot->composing);
    REQUIRE(snapshot->composition_text == u8"메모ㅅ");
}

TEST_CASE("Labels and badges read as static text", "[ui][access]")
{
    const luil::label_element label { luil::ui_element_id { kind_item, u8"hint" }, { .text = u8"안내 글" } };
    REQUIRE(label.accessibility().role == luil::access_role::static_text);
    REQUIRE(label.accessibility().name == u8"안내 글");

    const luil::badge_element badge { luil::ui_element_id { kind_item, u8"state" }, { .text = u8"새것" } };
    REQUIRE(badge.accessibility().role == luil::access_role::static_text);
    REQUIRE(badge.accessibility().name == u8"새것");
}

TEST_CASE("An image reads as an image only when described", "[ui][access]")
{
    const std::vector<std::uint8_t> pixels(4, 255);
    const luil::image_element described { luil::ui_element_id { kind_item, u8"chart" }, { .image = luil::make_rgba_image(1, 1, pixels), .description = u8"매출 그래프" } };
    REQUIRE(described.accessibility().role == luil::access_role::image);
    REQUIRE(described.accessibility().name == u8"매출 그래프");

    // 설명이 없으면 장식이라 접근 tree에서 접힌다 (HTML alt=""의 관례).
    const luil::image_element decorative { luil::ui_element_id { kind_item, u8"deco" }, { .image = luil::make_rgba_image(1, 1, pixels) } };
    REQUIRE(decorative.accessibility().role == luil::access_role::none);
}

TEST_CASE("A pressable picture reads as a button and takes the invoke", "[ui][access]")
{
    const std::vector<std::uint8_t> pixels(4, 255);
    const luil::image_config drawn { .image = luil::make_rgba_image(1, 1, pixels) };
    const auto require_button = [](luil::ui_element& element, const std::u8string_view name) {
        element.set_action(luil::ui_trigger::left_click, tagged_action(u8"press"));
        REQUIRE(element.accessibility().role == luil::access_role::button);
        REQUIRE(element.accessibility().name == name);
        REQUIRE(tag_of(luil::plan_access_request(element, { luil::access_command::invoke })) == u8"press");
    };

    luil::image_config described { drawn };
    described.description = u8"홈 그림";
    luil::image_element image { luil::ui_element_id { kind_item, u8"home" }, described };
    require_button(image, u8"홈 그림");
    // 앱이 단 이름은 설명보다 앞선다.
    image.set_access_name(u8"홈으로");
    require_button(image, u8"홈으로");

    // 설명이 없어도 이름을 달았거나 tooltip이 있으면 단추다.
    luil::image_element named { luil::ui_element_id { kind_item, u8"named" }, drawn };
    named.set_access_name(u8"닫기");
    require_button(named, u8"닫기");
    luil::image_element hinted { luil::ui_element_id { kind_item, u8"hinted" }, drawn };
    hinted.set_tooltip(u8"새로 고침");
    require_button(hinted, u8"새로 고침");
    // 설명은 tooltip보다 앞선다.
    luil::image_element both { luil::ui_element_id { kind_item, u8"both" }, described };
    both.set_tooltip(u8"처음 화면");
    require_button(both, u8"홈 그림");

    // 이름이 하나도 없으면 다른 element처럼 단추로 세우지 않는다.
    luil::image_element nameless { luil::ui_element_id { kind_item, u8"nameless" }, drawn };
    nameless.set_action(luil::ui_trigger::left_click, noop_action());
    REQUIRE(nameless.accessibility().role == luil::access_role::none);

    luil::glyph_element glyph { luil::ui_element_id { kind_item, u8"add" }, { .glyph = U'+', .description = u8"추가" } };
    require_button(glyph, u8"추가");
    glyph.set_access_name(u8"항목 추가");
    require_button(glyph, u8"항목 추가");
    luil::glyph_element quiet { luil::ui_element_id { kind_item, u8"quiet" }, { .glyph = U'+' } };
    quiet.set_tooltip(u8"더하기");
    require_button(quiet, u8"더하기");
    luil::glyph_element silent { luil::ui_element_id { kind_item, u8"silent" }, { .glyph = U'+' } };
    silent.set_action(luil::ui_trigger::left_click, noop_action());
    REQUIRE(silent.accessibility().role == luil::access_role::none);
}

TEST_CASE("Choice items read selection whichever style draws them", "[ui][access]")
{
    const luil::choice_message_factory select { [](const std::u8string&) { return luil::input_action {}; } };
    const luil::choice_group_element radios { { .owner = u8"coffee", .items = { { u8"latte", u8"라떼" }, { u8"mocha", u8"모카" } }, .selected = u8"latte", .select = select, .name = u8"커피" } };
    // 라디오 묶음은 항목들의 선택 container로 선다 — 항목의
    // SelectionItem이 container를 물으면 이 자리가 답이어야 한다.
    REQUIRE(radios.accessibility().role == luil::access_role::radio_group);
    // 묶음의 이름이 「무엇을 고르는 중인가」다. 항목만으로는 반쪽이다.
    REQUIRE(radios.accessibility().name == u8"커피");
    REQUIRE(radios.children()[0]->accessibility().role == luil::access_role::radio_button);
    REQUIRE(radios.children()[0]->accessibility().name == u8"라떼");
    REQUIRE(radios.children()[0]->accessibility().selected == true);
    REQUIRE(radios.children()[1]->accessibility().selected == false);
    // 켬/끔이 아니므로 Toggle의 자리를 내걸지 않는다.
    REQUIRE(radios.children()[0]->accessibility().checked.has_value() == false);

    // **토글 스타일도 같은 일을 한다** — 그리는 모양만 글자 버튼이다. 강조 채움은
    // 「기본 동작」에도 쓰이는 그림이라 버튼 혼자서는 그 둘을 가를 수 없고,
    // 지금 고른 값을 아는 묶음이 그 상태를 실어 준다.
    luil::choice_group_config toggle_config {};
    toggle_config.owner = u8"theme";
    toggle_config.style = luil::choice_style::toggle;
    toggle_config.items = { { u8"dark", u8"어두움" }, { u8"light", u8"밝음" } };
    toggle_config.selected = u8"dark";
    toggle_config.select = select;
    toggle_config.name = u8"테마";
    const luil::choice_group_element toggles { std::move(toggle_config) };
    REQUIRE(toggles.accessibility().role == luil::access_role::radio_group);
    REQUIRE(toggles.accessibility().name == u8"테마");
    REQUIRE(toggles.children()[0]->accessibility().role == luil::access_role::radio_button);
    REQUIRE(toggles.children()[0]->accessibility().name == u8"어두움");
    REQUIRE(toggles.children()[0]->accessibility().selected == true);
    REQUIRE(toggles.children()[1]->accessibility().selected == false);
    // 고르는 값이라 Toggle이 아니라 SelectionItem이다.
    REQUIRE(toggles.children()[0]->accessibility().checked.has_value() == false);

    // 선택을 싣지 않은 글자 버튼은 지금까지 그대로 단추다.
    const luil::text_button_element plain { luil::ui_element_id { kind_item, u8"save" }, luil::text_button_config { .text = u8"저장", .visual = luil::text_button_visual::accent } };
    REQUIRE(plain.accessibility().role == luil::access_role::button);
    REQUIRE(plain.accessibility().selected.has_value() == false);
}

TEST_CASE("A selection item finds its selection container, not just any parent", "[ui][access]")
{
    // 목록·탭 막대·라디오 묶음이 선택 container다 — SelectionItem의 짝인
    // Selection 패턴이 서는 자리와 같은 술어다.
    REQUIRE(luil::access_selection_container(luil::access_role::list));
    REQUIRE(luil::access_selection_container(luil::access_role::tab_list));
    REQUIRE(luil::access_selection_container(luil::access_role::radio_group));
    // 계층과 표도 항목(tree_item·data_item)을 고르는 container다.
    REQUIRE(luil::access_selection_container(luil::access_role::tree));
    REQUIRE(luil::access_selection_container(luil::access_role::table));
    REQUIRE(luil::access_selection_container(luil::access_role::tool_bar) == false);
    REQUIRE(luil::access_selection_container(luil::access_role::group) == false);
    REQUIRE(luil::access_selection_container(luil::access_role::list_item) == false);

    luil::list_config config {};
    config.owner = u8"files";
    config.items = { { .key = u8"a", .label = u8"가" }, { .key = u8"b", .label = u8"나" } };
    config.selected = u8"b";
    config.select = [](const std::u8string&) { return luil::input_action {}; };
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 48.0f }, 1.0f) };

    // 행을 감싸는 창·레인은 구조라 지나치고 목록이 container다.
    const luil::ui_element* const container { luil::access_selection_container_of(tree, { luil::ui_element_kind::list_row, u8"b" }) };
    REQUIRE(container != nullptr);
    REQUIRE(container->accessibility().role == luil::access_role::list);
    // 골라진 항목이 발행 순서 그대로 나온다 (이 저장소의 선택은 하나뿐이다).
    const std::vector<const luil::ui_element*> selected { luil::access_selected_items(*container) };
    REQUIRE(selected.size() == 1u);
    REQUIRE(selected.front()->id().owner == u8"b");

    // 묶음 밖의 홀로 선 라디오에는 container가 없다.
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(std::make_unique<luil::check_element>(
        luil::check_config { .owner = u8"pick", .style = luil::check_style::radio, .label = u8"하나", .checked = true, .toggle = noop_action() }));
    const luil::ui_tree lone { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 48.0f }, 1.0f) };
    REQUIRE(luil::access_selection_container_of(lone, { luil::ui_element_kind::check, u8"pick" }) == nullptr);
}

TEST_CASE("List rows read name, selection, and expansion", "[ui][access]")
{
    const luil::list_message_factory factory { [](const std::u8string&) { return luil::input_action {}; } };
    luil::list_config config {};
    config.owner = u8"files";
    config.items = {
        { .key = u8"a", .label = u8"가" },
        { .key = u8"b", .label = u8"나", .expansion = luil::list_expansion::collapsed },
        { .key = u8"c", .label = u8"다", .expansion = luil::list_expansion::expanded },
    };
    config.selected = u8"b";
    config.select = factory;
    config.toggle = factory;
    auto list { std::make_unique<luil::list_element>(std::move(config)) };
    REQUIRE(list->accessibility().role == luil::access_role::list);

    const luil::ui_tree tree { luil::make_arranged_tree(std::move(list), { 0.0f, 0.0f, 200.0f, 48.0f }, 1.0f) };
    const luil::ui_element* const leaf { tree.find({ luil::ui_element_kind::list_row, u8"a" }) };
    REQUIRE(leaf != nullptr);
    REQUIRE(leaf->accessibility().role == luil::access_role::list_item);
    REQUIRE(leaf->accessibility().name == u8"가");
    REQUIRE(leaf->accessibility().selected == false);
    // 펼침 상태는 가지에만 있다 — 잎에 "접힘"을 말하면 거짓이 된다.
    REQUIRE(leaf->accessibility().expanded.has_value() == false);

    const luil::ui_element* const branch { tree.find({ luil::ui_element_kind::list_row, u8"b" }) };
    REQUIRE(branch->accessibility().selected == true);
    REQUIRE(branch->accessibility().expanded == false);
    REQUIRE(tree.find({ luil::ui_element_kind::list_row, u8"c" })->accessibility().expanded == true);
}

TEST_CASE("A grouped list exposes its sticky headers by title", "[ui][access]")
{
    std::vector<luil::list_group> groups {};
    groups.push_back({ .key = u8"today", .title = u8"오늘" });
    const luil::grouped_list_element list { { .owner = u8"history" }, std::move(groups) };
    REQUIRE(list.accessibility().role == luil::access_role::list);
    REQUIRE(list.children()[0]->accessibility().role == luil::access_role::header);
    REQUIRE(list.children()[0]->accessibility().name == u8"오늘");
}

TEST_CASE("A tab reads its label and selection inside the tab list", "[ui][access]")
{
    const luil::tab_message_factory select { [](const std::u8string&) { return luil::input_action {}; } };
    luil::tab_bar_config config {};
    config.owner = u8"docs";
    config.items = { { .key = u8"one", .label = u8"첫째" }, { .key = u8"two", .label = u8"둘째" } };
    config.selected = u8"one";
    config.select = select;
    auto bar { std::make_unique<luil::tab_bar_element>(std::move(config)) };
    REQUIRE(bar->accessibility().role == luil::access_role::tab_list);

    const luil::ui_tree tree { luil::make_arranged_tree(std::move(bar), { 0.0f, 0.0f, 400.0f, 32.0f }, 1.0f) };
    const luil::ui_element* const tab { tree.find({ luil::ui_element_kind::tab, u8"one" }) };
    REQUIRE(tab != nullptr);
    REQUIRE(tab->accessibility().role == luil::access_role::tab);
    REQUIRE(tab->accessibility().name == u8"첫째");
    REQUIRE(tab->accessibility().selected == true);
    REQUIRE(tree.find({ luil::ui_element_kind::tab, u8"two" })->accessibility().selected == false);
}

TEST_CASE("The tab overflow button is named by its tooltip", "[ui][access]")
{
    const luil::tab_message_factory select { [](const std::u8string&) { return luil::input_action {}; } };
    luil::tab_bar_config config {};
    config.owner = u8"docs";
    config.items = { { .key = u8"one", .label = u8"첫째" }, { .key = u8"two", .label = u8"둘째" }, { .key = u8"three", .label = u8"셋째" } };
    config.selected = u8"one";
    config.select = select;
    config.overflow = noop_action();
    config.overflow_tooltip = u8"탭 더 보기";

    // 탭 셋이 들어가지 않는 폭이라 넘침 버튼이 선다.
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::tab_bar_element>(std::move(config)), { 0.0f, 0.0f, 300.0f, 32.0f }, 1.0f) };
    const luil::ui_element* const button { tree.find({ luil::ui_element_kind::tab_overflow, u8"docs" }) };
    REQUIRE(button != nullptr);
    REQUIRE(button->visible());
    // 이름이 생겨 기본 구현이 단추로 승격한다 — 이름이 없으면 접근 tree에서 빠진다.
    REQUIRE(button->accessibility().role == luil::access_role::button);
    REQUIRE(button->accessibility().name == u8"탭 더 보기");
}

TEST_CASE("Menu items read their labels", "[ui][access]")
{
    const luil::menu_message_factory select { [](const std::u8string&) { return luil::input_action {}; } };
    const luil::menu_element menu { { .owner = u8"context", .items = { { .key = u8"open", .label = u8"열기" } }, .select = select } };
    REQUIRE(menu.accessibility().role == luil::access_role::menu);
    REQUIRE(menu.children()[0]->accessibility().role == luil::access_role::menu_item);
    REQUIRE(menu.children()[0]->accessibility().name == u8"열기");
}

TEST_CASE("A group reads its title and collapse state", "[ui][access]")
{
    const luil::group_element open { { .owner = u8"advanced", .title = u8"고급", .collapsed = false, .toggle = noop_action() } };
    REQUIRE(open.accessibility().role == luil::access_role::group);
    REQUIRE(open.accessibility().name == u8"고급");
    REQUIRE(open.accessibility().expanded == true);
    // 제목 줄은 누를 수 있으면 접기 단추다.
    REQUIRE(open.children()[0]->accessibility().role == luil::access_role::button);
    REQUIRE(open.children()[0]->accessibility().name == u8"고급");

    // `toggle`만 있으면 제목 줄에는 펼침이 없다 — 실으면 누를 길이 사라진다.
    REQUIRE(open.children()[0]->accessibility().expanded.has_value() == false);

    // 접을 길이 없는 묶음은 펼침을 알리지 않는다.
    const luil::group_element still { { .owner = u8"fixed", .title = u8"고정", .collapsed = true } };
    REQUIRE(still.accessibility().expanded.has_value() == false);
    REQUIRE(still.children()[0]->accessibility().role == luil::access_role::static_text);
    REQUIRE(still.children()[0]->accessibility().expanded.has_value() == false);

    // 절대 메시지가 있으면 초점이 서는 제목 줄도 같은 펼침을 알린다.
    const auto set_collapsed = [](const bool next) { return luil::make_app_action(access_state_intent { u8"advanced", next }); };
    for (const bool collapsed : { false, true })
    {
        const luil::group_element section { { .owner = u8"advanced", .title = u8"고급", .collapsed = collapsed, .set_collapsed = set_collapsed } };
        REQUIRE(section.accessibility().expanded == (collapsed == false));
        REQUIRE(section.children()[0]->accessibility().role == luil::access_role::button);
        REQUIRE(section.children()[0]->accessibility().expanded == (collapsed == false));
    }
}

TEST_CASE("A caption reads as the title bar and its window buttons carry tooltips", "[ui][access]")
{
    luil::caption_config config {};
    config.title = u8"luil demo";
    config.minimize_tooltip = u8"Minimize";
    const luil::caption_element caption { config };
    REQUIRE(caption.accessibility().role == luil::access_role::title_bar);
    REQUIRE(caption.accessibility().name == u8"luil demo");

    // 창 버튼은 재정의 없이 기본 규칙으로 승격된다 — 누를 수 있고 tooltip이 있다.
    bool found { false };
    for (const std::unique_ptr<luil::ui_element>& child : caption.children())
    {
        if (child->id().kind != luil::ui_element_kind::caption_minimize)
            continue;
        found = true;
        REQUIRE(child->accessibility().role == luil::access_role::button);
        REQUIRE(child->accessibility().name == u8"Minimize");
    }
    REQUIRE(found);
}

TEST_CASE("A modal host reads as a dialog and its scrim stays silent", "[ui][access]")
{
    const luil::modal_host_element host { { .owner = u8"confirm", .name = u8"이 파일을 지울까요", .outside = noop_action() } };
    REQUIRE(host.accessibility().role == luil::access_role::dialog);
    // 화면 읽기는 dialog가 뜨는 순간 이 이름을 말한다.
    REQUIRE(host.accessibility().name == u8"이 파일을 지울까요");
    // scrim은 바깥 클릭 액션이 있어도 이름이 없어 승격되지 않는다.
    REQUIRE(host.children()[0]->id().kind == luil::ui_element_kind::modal_scrim);
    REQUIRE(host.children()[0]->accessibility().role == luil::access_role::none);
}

TEST_CASE("A toast reads as an alert with its message", "[ui][access]")
{
    const luil::toast_element toast { { .id = u8"saved", .text = u8"저장했다", .severity = luil::toast_severity::success } };
    REQUIRE(toast.accessibility().role == luil::access_role::alert);
    REQUIRE(toast.accessibility().name == u8"저장했다");
}

namespace {
    [[nodiscard]] luil::info_bar_config sync_bar()
    {
        luil::info_bar_config config {};
        config.owner = u8"sync";
        config.severity = luil::ui_severity::error;
        config.title = u8"동기화하지 못했습니다";
        config.message = u8"서버에 닿지 않습니다.";
        config.action_label = u8"다시 시도";
        config.action = tagged_action(u8"retry");
        config.close = tagged_action(u8"dismiss");
        return config;
    }

    [[nodiscard]] std::unique_ptr<test_panel> info_bar_page(luil::info_bar_config config)
    {
        auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"page" }) };
        page->add(std::make_unique<luil::info_bar_element>(std::move(config)));
        page->arrange({ { 0.0f, 0.0f, 600.0f, 80.0f }, 1.0f });
        return page;
    }
}

TEST_CASE("An info bar reads as an alert with its two buttons as children", "[ui][access][info-bar]")
{
    const auto page { info_bar_page(sync_bar()) };
    const luil::ui_element& bar { *page->children()[0] };
    REQUIRE(bar.accessibility().role == luil::access_role::alert);
    REQUIRE(bar.accessibility().name == u8"오류 동기화하지 못했습니다 서버에 닿지 않습니다.");

    // 글 노드는 따로 서지 않는다. 막대 아래 단추 둘이 서고, 토스트와 같은 모양이다.
    const std::vector<const luil::ui_element*> children { luil::access_children(bar) };
    REQUIRE(children.size() == 2u);
    REQUIRE(children[0]->id() == luil::ui_element_id { luil::ui_element_kind::info_bar_action, u8"sync" });
    REQUIRE(children[1]->id() == luil::ui_element_id { luil::ui_element_kind::info_bar_close, u8"sync" });
    REQUIRE(children[0]->accessibility().role == luil::access_role::button);
    REQUIRE(children[0]->accessibility().name == u8"다시 시도");
    REQUIRE(children[1]->accessibility().role == luil::access_role::button);
    REQUIRE(children[1]->accessibility().name == u8"닫기");

    // 단추는 Invoke로 눌린다. 막대는 닫는 일을 하지 않고 앱의 액션이 나갈 뿐이다.
    REQUIRE(tag_of(luil::plan_access_request(*children[0], { luil::access_command::invoke })) == u8"retry");
    REQUIRE(tag_of(luil::plan_access_request(*children[1], { luil::access_command::invoke })) == u8"dismiss");
}

TEST_CASE("An info bar without buttons has no children in the access tree", "[ui][access][info-bar]")
{
    luil::info_bar_config config { sync_bar() };
    config.action = nullptr;
    config.close = nullptr;
    const auto page { info_bar_page(std::move(config)) };
    REQUIRE(luil::access_children(*page->children()[0]).empty());
    REQUIRE(page->children()[0]->accessibility().role == luil::access_role::alert);
}

TEST_CASE("A pressable element with a name reads as a button by default", "[ui][access]")
{
    test_panel card { luil::ui_element_id { kind_item, u8"card" } };
    REQUIRE(card.accessibility().role == luil::access_role::none);

    // 누를 수 있어도 이름이 없으면 승격하지 않는다 — 이름 없는 단추는 소음이다.
    card.set_action(luil::ui_trigger::left_click, noop_action());
    REQUIRE(card.accessibility().role == luil::access_role::none);

    card.set_tooltip(u8"열기");
    REQUIRE(card.accessibility().role == luil::access_role::button);
    REQUIRE(card.accessibility().name == u8"열기");

    // 글자 탐색이 보는 글이 tooltip보다 먼저다.
    card.set_search_label(u8"문서");
    REQUIRE(card.accessibility().name == u8"문서");
}

// --- 접근 실행 (accessibility-action-design.md) ---

TEST_CASE("An access command becomes the element's click at its centre", "[ui][access]")
{
    luil::text_button_element button { luil::ui_element_id { kind_item, u8"confirm" }, { .text = u8"확인" } };
    button.set_action(luil::ui_trigger::left_click, tagged_action(u8"confirm"));
    button.arrange({ { 10.0f, 20.0f, 100.0f, 40.0f }, 1.0f });
    REQUIRE(tag_of(luil::plan_access_request(button, {})) == u8"confirm");

    // 좌표는 요소의 한가운데다 — 포인터가 관여하지 않은 실행의 통상 규칙이다.
    luil::ui_action_context seen {};
    button.set_action(luil::ui_trigger::left_click, [&seen](const luil::ui_action_context& context) -> std::vector<luil::input_action> {
        seen = context;
        return {};
    });
    REQUIRE(luil::plan_access_request(button, {}).has_value());
    REQUIRE(seen.element.owner == u8"confirm");
    REQUIRE(seen.x == 60.0f);
    REQUIRE(seen.y == 40.0f);

    // 누를 자리가 없으면 할 수 없는 일이다 — 마우스로 누를 수 없는 것은 보조 기술로도 누를 수 없다.
    REQUIRE(luil::plan_access_request(*make_note(u8"note", u8"안내"), {}).has_value() == false);
    // 상태가 없는 요소에는 상태 명령이 서지 않는다.
    REQUIRE(luil::plan_access_request(button, { luil::access_command::toggle }).has_value() == false);
    REQUIRE(luil::plan_access_request(button, { luil::access_command::expand }).has_value() == false);
    REQUIRE(luil::plan_access_request(button, { luil::access_command::set_value, 1.0f }).has_value() == false);
}

TEST_CASE("A checkbox toggles where a radio selects", "[ui][access]")
{
    const luil::check_element box { { .owner = u8"alerts", .label = u8"알림", .toggle = tagged_action(u8"alerts") } };
    REQUIRE(tag_of(luil::plan_access_request(box, { luil::access_command::toggle })) == u8"alerts");
    REQUIRE(luil::plan_access_request(box, { luil::access_command::select }).has_value() == false);

    const luil::check_element radio { { .owner = u8"pick", .style = luil::check_style::radio, .label = u8"하나", .toggle = tagged_action(u8"pick") } };
    REQUIRE(luil::plan_access_request(radio, { luil::access_command::toggle }).has_value() == false);
    REQUIRE(tag_of(luil::plan_access_request(radio, { luil::access_command::select })) == u8"pick");

    // 이미 골라진 라디오는 할 일이 없다 — 실행이 클릭 하나라 그대로 흘리면 도리어 뒤집는다.
    const luil::check_element chosen { { .owner = u8"pick", .style = luil::check_style::radio, .checked = true, .toggle = tagged_action(u8"pick") } };
    require_nothing_to_do(luil::plan_access_request(chosen, { luil::access_command::select }));
}

TEST_CASE("A group collapses through an absolute message and an open group does nothing", "[ui][access]")
{
    const auto set_collapsed { [](const bool collapsed) { return luil::make_app_action(access_state_intent { u8"advanced", collapsed }); } };
    const luil::group_element open { { .owner = u8"advanced", .title = u8"고급", .toggle = tagged_action(u8"advanced"), .set_collapsed = set_collapsed } };
    // Expand는 "펼쳐진 상태로 만들라"이지 "펼침을 뒤집으라"가 아니다.
    require_nothing_to_do(luil::plan_access_request(open, { luil::access_command::expand }));
    // 접기는 목표 상태를 실은 절대 메시지다 — 오래된 발행본을 보고 같은 명령이
    // 두 번 와도 같은 상태가 두 번 실릴 뿐, 겹쳐 뒤집히지 않는다.
    const access_state_intent first { state_of(luil::plan_access_request(open, { luil::access_command::collapse })) };
    REQUIRE(first.tag == u8"advanced");
    REQUIRE(first.state == true);
    const access_state_intent again { state_of(luil::plan_access_request(open, { luil::access_command::collapse })) };
    REQUIRE(again.state == first.state);
    // 초점이 서는 제목 줄도 같은 두 명령을 절대 메시지로 받는다.
    const luil::ui_element& open_header { *open.children().front() };
    require_nothing_to_do(luil::plan_access_request(open_header, { luil::access_command::expand }));
    REQUIRE(state_of(luil::plan_access_request(open_header, { luil::access_command::collapse })).state == true);

    // 절대 메시지가 없으면 토글 클릭으로 물러서지 않는다 — 그 길이 곧 겹쳐
    // 뒤집히는 길이라, 이 자리에서 할 수 없는 일로 거절된다.
    const luil::group_element toggle_only { { .owner = u8"legacy", .title = u8"옛", .toggle = tagged_action(u8"legacy") } };
    REQUIRE(luil::plan_access_request(toggle_only, { luil::access_command::collapse }).has_value() == false);
    // 그런 제목 줄은 누르는 단추로 남는다.
    REQUIRE(tag_of(luil::plan_access_request(*toggle_only.children().front(), { luil::access_command::invoke })) == u8"legacy");
    // 토글 없이 절대 메시지만 있으면 머리행의 클릭이 그 factory에서 나온다.
    const luil::group_element absolute_only { { .owner = u8"advanced", .title = u8"고급", .collapsed = true, .set_collapsed = set_collapsed } };
    const luil::ui_element& header { *absolute_only.children().front() };
    const luil::ui_action* const click { header.action(luil::ui_trigger::left_click) };
    REQUIRE(click != nullptr);
    const std::optional<std::vector<luil::input_action>> pressed { (*click)({}) };
    REQUIRE(state_of(pressed).state == false);

    const luil::group_element fixed { { .owner = u8"fixed", .title = u8"고정" } };
    REQUIRE(luil::plan_access_request(fixed, { luil::access_command::collapse }).has_value() == false);
}

TEST_CASE("A list row expands through its expander, not its selection", "[ui][access]")
{
    luil::list_config config {};
    config.owner = u8"files";
    config.items = { { .key = u8"a", .label = u8"가" }, { .key = u8"b", .label = u8"나", .expansion = luil::list_expansion::collapsed } };
    config.selected = u8"a";
    config.select = [](const std::u8string& key) { return luil::make_app_action(access_intent { u8"select:" + key }); };
    config.toggle = [](const std::u8string& key) { return luil::make_app_action(access_intent { u8"toggle:" + key }); };
    config.set_expanded = [](const std::u8string& key, const bool expanded) { return luil::make_app_action(access_state_intent { key, expanded }); };
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 64.0f }, 1.0f) };

    const luil::ui_element* const branch { tree.find({ luil::ui_element_kind::list_row, u8"b" }) };
    REQUIRE(branch != nullptr);
    REQUIRE(tag_of(luil::plan_access_request(*branch, { luil::access_command::select })) == u8"select:b");
    // 행의 클릭은 고르기다 — 펼침은 삼각형이 쥔다. 펼치기는 목표 상태를 실은
    // 절대 메시지라, 같은 명령이 두 번 와도 겹쳐 뒤집히지 않는다.
    const access_state_intent expand { state_of(luil::plan_access_request(*branch, { luil::access_command::expand })) };
    REQUIRE(expand.tag == u8"b");
    REQUIRE(expand.state == true);
    REQUIRE(state_of(luil::plan_access_request(*branch, { luil::access_command::expand })).state == true);

    // 잎에는 펼침이 없다.
    const luil::ui_element* const leaf { tree.find({ luil::ui_element_kind::list_row, u8"a" }) };
    REQUIRE(leaf != nullptr);
    REQUIRE(luil::plan_access_request(*leaf, { luil::access_command::expand }).has_value() == false);
}

TEST_CASE("Expansion without an absolute message refuses assistive writes", "[ui][access]")
{
    // 토글 factory만 있으면 삼각형 클릭은 서지만, 접근 실행은 거절된다 —
    // 토글은 오래된 발행본 기준으로 겹쳐 뒤집히는 길이다.
    luil::list_config config {};
    config.owner = u8"files";
    config.items = { { .key = u8"b", .label = u8"나", .expansion = luil::list_expansion::collapsed } };
    config.select = [](const std::u8string& key) { return luil::make_app_action(access_intent { u8"select:" + key }); };
    config.toggle = [](const std::u8string& key) { return luil::make_app_action(access_intent { u8"toggle:" + key }); };
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 64.0f }, 1.0f) };

    const luil::ui_element* const branch { tree.find({ luil::ui_element_kind::list_row, u8"b" }) };
    REQUIRE(branch != nullptr);
    REQUIRE(branch->accessibility().expanded == false);
    REQUIRE(luil::plan_access_request(*branch, { luil::access_command::expand }).has_value() == false);

    // 절대 메시지만 있으면 삼각형의 클릭이 그 factory에서 나온다 (지금 상태의 반대).
    luil::list_config absolute {};
    absolute.owner = u8"files";
    absolute.items = { { .key = u8"b", .label = u8"나", .expansion = luil::list_expansion::collapsed } };
    absolute.set_expanded = [](const std::u8string& key, const bool expanded) { return luil::make_app_action(access_state_intent { key, expanded }); };
    const luil::ui_tree tree_absolute { luil::make_arranged_tree(std::make_unique<luil::list_element>(std::move(absolute)), { 0.0f, 0.0f, 200.0f, 64.0f }, 1.0f) };
    const luil::ui_element* const expander { tree_absolute.find({ luil::ui_element_kind::list_expander, u8"b" }) };
    REQUIRE(expander != nullptr);
    const luil::ui_action* const click { expander->action(luil::ui_trigger::left_click) };
    REQUIRE(click != nullptr);
    const std::optional<std::vector<luil::input_action>> pressed { (*click)({}) };
    REQUIRE(state_of(pressed).tag == u8"b");
    REQUIRE(state_of(pressed).state == true);
}

TEST_CASE("A slider and a scrollbar carry a target value as an absolute message", "[ui][access]")
{
    luil::slider_config slider_config {};
    slider_config.maximum = 10.0f;
    slider_config.value = 3.0f;
    slider_config.change = [](const float delta) { return luil::make_app_action(access_delta_intent { delta }); };
    slider_config.change_to = [](const float value) { return luil::make_app_action(access_value_intent { value }); };
    const luil::slider_element slider { luil::ui_element_id { kind_item, u8"volume" }, slider_config };
    // 목표 값이 그대로 실린다 — 델타 환산은 오래된 발행본 기준으로 겹쳐 쌓인다.
    // 같은 목표가 두 번 와도(다음 frame 전) 같은 절대 값이라 두 배로 움직이지
    // 않는다.
    REQUIRE(value_of(luil::plan_access_request(slider, { luil::access_command::set_value, 7.5f })) == 7.5f);
    REQUIRE(value_of(luil::plan_access_request(slider, { luil::access_command::set_value, 7.5f })) == 7.5f);
    // 범위 밖은 끝으로 자른다 (그리기와 같은 자르기 함수다).
    REQUIRE(value_of(luil::plan_access_request(slider, { luil::access_command::set_value, 99.0f })) == 10.0f);
    require_nothing_to_do(luil::plan_access_request(slider, { luil::access_command::set_value, 3.0f }));

    luil::scrollbar_config bar_config {};
    bar_config.scroll = [](const float delta) { return luil::make_app_action(access_delta_intent { delta }); };
    bar_config.scroll_to = [](const float offset) { return luil::make_app_action(access_value_intent { offset }); };
    bar_config.content_height = 400.0f;
    bar_config.viewport_height = 100.0f;
    bar_config.scroll_offset = 60.0f;
    luil::scrollbar_element bar { luil::ui_element_id { kind_item, u8"scroll" }, bar_config };
    bar.arrange({ { 0.0f, 0.0f, 8.0f, 100.0f }, 1.0f });
    // 범위는 흘릴 수 있는 양이다 (내용 − 창). 자리도 절대 메시지로 나간다.
    REQUIRE(value_of(luil::plan_access_request(bar, { luil::access_command::set_value, 200.0f })) == 200.0f);
    REQUIRE(value_of(luil::plan_access_request(bar, { luil::access_command::set_value, 999.0f })) == 300.0f);
    require_nothing_to_do(luil::plan_access_request(bar, { luil::access_command::set_value, 60.0f }));
}

TEST_CASE("Display-only value elements refuse to be set", "[ui][access]")
{
    // 표시 전용 막대는 끌기도 키도 없다 — 값 정하기도 같다. 판정이 산술보다 앞이라
    // 지금 값으로 물어도 "없음"이 나온다 — `IsReadOnly`가 그 답에 얹힌다.
    const luil::slider_element display { luil::ui_element_id { kind_item, u8"level" }, { .maximum = 10.0f, .value = 3.0f } };
    REQUIRE(display.accessibility().range.has_value());
    REQUIRE(luil::plan_access_request(display, { luil::access_command::set_value, 5.0f }).has_value() == false);
    REQUIRE(luil::plan_access_request(display, { luil::access_command::set_value, 3.0f }).has_value() == false);

    // 델타 factory만 있는 막대도 값 정하기는 거절한다 — 절대 메시지가 없으면
    // 환산으로 물러서지 않는다. 그 환산이 곧 겹쳐 쌓이는 길이다.
    luil::slider_config delta_only {};
    delta_only.maximum = 10.0f;
    delta_only.value = 3.0f;
    delta_only.change = [](const float delta) { return luil::make_app_action(access_delta_intent { delta }); };
    const luil::slider_element relative { luil::ui_element_id { kind_item, u8"volume" }, delta_only };
    REQUIRE(luil::plan_access_request(relative, { luil::access_command::set_value, 5.0f }).has_value() == false);

    const luil::progress_element progress { luil::ui_element_id { kind_item, u8"load" }, { .value = 0.4f } };
    REQUIRE(luil::plan_access_request(progress, { luil::access_command::set_value, 0.8f }).has_value() == false);

    // 흘릴 것이 없는 막대도 마찬가지다.
    luil::scrollbar_config short_config {};
    short_config.scroll = [](const float delta) { return luil::make_app_action(access_delta_intent { delta }); };
    short_config.scroll_to = [](const float offset) { return luil::make_app_action(access_value_intent { offset }); };
    short_config.content_height = 50.0f;
    short_config.viewport_height = 100.0f;
    luil::scrollbar_element still { luil::ui_element_id { kind_item, u8"scroll" }, short_config };
    still.arrange({ { 0.0f, 0.0f, 8.0f, 100.0f }, 1.0f });
    REQUIRE(luil::plan_access_request(still, { luil::access_command::set_value, 10.0f }).has_value() == false);
}

TEST_CASE("A dropdown opens and closes through an absolute message", "[ui][access]")
{
    const auto set_open { [](const bool open) { return luil::make_app_action(access_state_intent { u8"roast", open }); } };
    const luil::dropdown_element closed { { .owner = u8"roast", .placeholder = u8"원두", .open = false, .set_open = set_open } };
    // 열기는 목표 상태를 실은 절대 메시지다 — 같은 명령 둘이 열었다 도로 닫지
    // 않는다.
    REQUIRE(state_of(luil::plan_access_request(closed, { luil::access_command::expand })).state == true);
    REQUIRE(state_of(luil::plan_access_request(closed, { luil::access_command::expand })).state == true);
    require_nothing_to_do(luil::plan_access_request(closed, { luil::access_command::collapse }));
    // 절대 메시지만 있으면 클릭도 그 factory에서 나온다 (지금 상태의 반대).
    const luil::ui_action* const click { closed.action(luil::ui_trigger::left_click) };
    REQUIRE(click != nullptr);
    REQUIRE(state_of((*click)({})).state == true);

    // 토글 액션만 있으면 클릭은 서지만 접근 실행은 거절된다.
    const luil::dropdown_element toggling { { .owner = u8"roast", .placeholder = u8"원두", .open = false, .toggle = tagged_action(u8"roast") } };
    REQUIRE(luil::plan_access_request(toggling, { luil::access_command::expand }).has_value() == false);
}

namespace {
    [[nodiscard]] luil::split_button_config split_config(const bool open)
    {
        luil::split_button_config config {};
        config.owner = u8"save";
        config.look.text = u8"저장";
        config.invoke = tagged_action(u8"save");
        config.open = open;
        config.set_open = [](const bool target) { return luil::make_app_action(access_state_intent { u8"save", target }); };
        return config;
    }

    [[nodiscard]] std::unique_ptr<test_panel> split_page(luil::split_button_config config)
    {
        auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"page" }) };
        page->add(std::make_unique<luil::split_button_element>(std::move(config)));
        page->arrange({ { 0.0f, 0.0f, 200.0f, 28.0f }, 1.0f });
        return page;
    }
}

TEST_CASE("A split button folds into two sibling buttons, a body and an arrow", "[ui][access][split-button]")
{
    const auto page { split_page(split_config(false)) };
    // root는 구조일 뿐이라 접근 tree에서 접히고 두 절반이 형제로 선다.
    REQUIRE(page->children()[0]->accessibility().role == luil::access_role::none);
    const std::vector<const luil::ui_element*> siblings { luil::access_children(*page) };
    REQUIRE(siblings.size() == 2u);
    const luil::ui_element& body { *siblings[0] };
    const luil::ui_element& arrow { *siblings[1] };
    REQUIRE(body.id() == luil::ui_element_id { luil::ui_element_kind::split_button_body, u8"save" });
    REQUIRE(arrow.id() == luil::ui_element_id { luil::ui_element_kind::split_button_arrow, u8"save" });

    // 본체는 글로 읽히는 단추이고 펼침 상태가 없다.
    const luil::access_info body_info { body.accessibility() };
    REQUIRE(body_info.role == luil::access_role::button);
    REQUIRE(body_info.name == u8"저장");
    REQUIRE(body_info.expanded.has_value() == false);
    // 화살표는 본체 글 뒤에 기본 문구를 붙인 이름의 단추이고 펼침 상태를 알린다.
    const luil::access_info arrow_info { arrow.accessibility() };
    REQUIRE(arrow_info.role == luil::access_role::button);
    REQUIRE(arrow_info.name == u8"저장 옵션");
    REQUIRE(arrow_info.expanded == false);
    REQUIRE(split_page(split_config(true))->children()[0]->children()[1]->accessibility().expanded == true);

    // 앱이 이름을 주면 그 이름이다.
    luil::split_button_config named { split_config(false) };
    named.arrow_name = u8"저장 방식";
    REQUIRE(split_page(std::move(named))->children()[0]->children()[1]->accessibility().name == u8"저장 방식");
    // 본체 글이 없으면 툴팁이 이름의 대신이고, 화살표 이름도 그것을 따른다.
    luil::split_button_config iconic { split_config(false) };
    iconic.look.text = {};
    iconic.tooltip = u8"저장";
    const auto iconic_page { split_page(std::move(iconic)) };
    REQUIRE(iconic_page->children()[0]->children()[0]->accessibility().name == u8"저장");
    REQUIRE(iconic_page->children()[0]->children()[1]->accessibility().name == u8"저장 옵션");
}

TEST_CASE("A split button's body invokes and its arrow expands through an absolute message", "[ui][access][split-button]")
{
    const auto closed_page { split_page(split_config(false)) };
    const std::vector<const luil::ui_element*> closed { luil::access_children(*closed_page) };
    // 본체는 눌리기만 한다. 펼치기는 할 수 없는 일이다.
    REQUIRE(tag_of(luil::plan_access_request(*closed[0], { luil::access_command::invoke })) == u8"save");
    REQUIRE(luil::plan_access_request(*closed[0], { luil::access_command::expand }).has_value() == false);

    // 화살표의 펼치기는 목표 상태를 실은 절대 메시지다. 같은 명령이 거듭 와도 같은 상태가 실린다.
    REQUIRE(state_of(luil::plan_access_request(*closed[1], { luil::access_command::expand })).state == true);
    REQUIRE(state_of(luil::plan_access_request(*closed[1], { luil::access_command::expand })).state == true);
    require_nothing_to_do(luil::plan_access_request(*closed[1], { luil::access_command::collapse }));

    const auto open_page { split_page(split_config(true)) };
    const std::vector<const luil::ui_element*> open { luil::access_children(*open_page) };
    REQUIRE(state_of(luil::plan_access_request(*open[1], { luil::access_command::collapse })).state == false);
    REQUIRE(state_of(luil::plan_access_request(*open[1], { luil::access_command::collapse })).state == false);
    require_nothing_to_do(luil::plan_access_request(*open[1], { luil::access_command::expand }));

    // 절대 메시지가 없으면 화살표는 읽기만 서고 쓰기는 거절된다.
    luil::split_button_config read_only { split_config(false) };
    read_only.set_open = nullptr;
    const auto read_only_page { split_page(std::move(read_only)) };
    const std::vector<const luil::ui_element*> frozen { luil::access_children(*read_only_page) };
    REQUIRE(frozen[1]->accessibility().expanded == false);
    REQUIRE(luil::plan_access_request(*frozen[1], { luil::access_command::expand }).has_value() == false);
}

TEST_CASE("A split button without a body is a single button that reports its open state", "[ui][access][split-button]")
{
    luil::split_button_config config { split_config(true) };
    config.invoke = nullptr;
    const auto page { split_page(std::move(config)) };
    const std::vector<const luil::ui_element*> nodes { luil::access_children(*page) };
    REQUIRE(nodes.size() == 1u);
    // 한 노드의 단추에 펼침이 붙고 이름은 본체 글이다.
    const luil::access_info info { nodes[0]->accessibility() };
    REQUIRE(info.role == luil::access_role::button);
    REQUIRE(info.name == u8"저장");
    REQUIRE(info.expanded == true);
    REQUIRE(state_of(luil::plan_access_request(*nodes[0], { luil::access_command::collapse })).state == false);
}

TEST_CASE("Only elements a person could reach are execution targets", "[ui][access]")
{
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto behind { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"behind" }, luil::text_button_config { .text = u8"뒤" }) };
    behind->set_action(luil::ui_trigger::left_click, tagged_action(u8"behind"));
    root->add(std::move(behind));
    auto hidden { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"hidden" }, luil::text_button_config { .text = u8"숨음" }) };
    hidden->set_visible(false);
    root->add(std::move(hidden));

    const luil::ui_tree open { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };
    REQUIRE(luil::access_reachable(open, { kind_item, u8"behind" }));
    // 보이지 않는 것은 읽을 자리도 실행할 자리도 아니다 (넘치지 않은 탭의 넘침 버튼이 그렇다).
    REQUIRE(luil::access_reachable(open, { kind_item, u8"hidden" }) == false);
    REQUIRE(luil::access_reachable(open, { kind_item, u8"gone" }) == false);

    // 가둠이 서면 그 밖은 손이 닿지 않는다 — scrim이 포인터를, 가둠이 키보드를 막는 그 자리다.
    auto trapped_root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto outside { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"behind" }, luil::text_button_config { .text = u8"뒤" }) };
    outside->set_action(luil::ui_trigger::left_click, tagged_action(u8"behind"));
    trapped_root->add(std::move(outside));
    auto dialog { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"dialog" }) };
    dialog->set_focus_trap(true);
    auto inside { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"inside" }, luil::text_button_config { .text = u8"안" }) };
    inside->set_action(luil::ui_trigger::left_click, tagged_action(u8"inside"));
    dialog->add(std::move(inside));
    trapped_root->add(std::move(dialog));

    const luil::ui_tree modal { luil::make_arranged_tree(std::move(trapped_root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };
    REQUIRE(luil::access_reachable(modal, { kind_item, u8"inside" }));
    REQUIRE(luil::access_reachable(modal, { kind_item, u8"behind" }) == false);
}

TEST_CASE("A child under a hidden parent is out of reach", "[ui][access]")
{
    // 부모 panel만 숨기면 자식의 visible 플래그는 참으로 남는다 — 경로 전체를
    // 보지 않으면 사람이 누를 수 없는 것을 보조 기술이 누르게 된다.
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto section { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"section" }) };
    auto child { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"child" }, luil::text_button_config { .text = u8"자식" }) };
    child->set_action(luil::ui_trigger::left_click, tagged_action(u8"child"));
    section->add(std::move(child));
    section->set_visible(false);
    root->add(std::move(section));

    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };
    // 색인에는 있고 자기 플래그도 참이다 — 숨은 것은 조상이다.
    const luil::ui_element* const found { tree.find({ kind_item, u8"child" }) };
    REQUIRE(found != nullptr);
    REQUIRE(found->visible());
    REQUIRE(luil::access_reachable(tree, { kind_item, u8"child" }) == false);
    REQUIRE(tree.visibly_contains({ kind_item, u8"child" }) == false);
    // 조상이 숨은 자리는 접근 색인에도 없다 — 탐색도 같은 답이다.
    REQUIRE(luil::access_parent(tree, { kind_item, u8"child" }) == nullptr);
    REQUIRE(luil::access_sibling(tree, { kind_item, u8"child" }, true) == nullptr);
}

TEST_CASE("Accessibility queries answer an empty tree without a root", "[ui][access]")
{
    // 공개 API가 null root를 허용하므로 접근성 질의도 역참조 없이 "없다"로 답한다.
    const luil::ui_tree empty { nullptr };
    REQUIRE(luil::access_reachable(empty, { kind_item, u8"gone" }) == false);
    REQUIRE(luil::access_parent(empty, { kind_item, u8"gone" }) == nullptr);
    REQUIRE(luil::access_sibling(empty, { kind_item, u8"gone" }, true) == nullptr);
    REQUIRE(empty.access_top_level().empty());
    REQUIRE(luil::access_element_at(empty, 10.0f, 10.0f) == nullptr);
}

TEST_CASE("The access tree collapses structural containers and skips hidden branches", "[ui][access]")
{
    test_panel root { luil::ui_element_id { kind_panel, u8"root" } };
    root.add(make_note(u8"outer", u8"바깥"));
    auto inner { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"inner" }) };
    inner->add(make_note(u8"nested", u8"안쪽"));
    root.add(std::move(inner));
    auto hidden { make_note(u8"hidden", u8"숨김") };
    hidden->set_visible(false);
    root.add(std::move(hidden));

    const std::vector<const luil::ui_element*> children { luil::access_children(root) };
    REQUIRE(children.size() == 2);
    REQUIRE(children[0]->accessibility().name == u8"바깥");
    REQUIRE(children[1]->accessibility().name == u8"안쪽");
}

TEST_CASE("The access parent is the nearest accessible ancestor", "[ui][access]")
{
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    luil::group_config section_config { .owner = u8"advanced", .title = u8"고급", .toggle = noop_action(), .content_height = 20.0f };
    auto section { std::make_unique<luil::group_element>(std::move(section_config), make_note(u8"nested", u8"안쪽")) };
    root->add(std::move(section));
    root->add(make_note(u8"outer", u8"바깥"));
    const luil::ui_tree tree { std::move(root) };

    const luil::ui_element_id group_id { luil::ui_element_kind::group, u8"advanced" };
    REQUIRE(luil::access_parent(tree, { kind_item, u8"nested" }) == tree.find(group_id));
    // 구조(root panel)만 감싼 자리의 부모는 창(fragment root)이다.
    REQUIRE(luil::access_parent(tree, group_id) == nullptr);
    REQUIRE(luil::access_parent(tree, { kind_item, u8"outer" }) == nullptr);
}

TEST_CASE("Access siblings follow the collapsed order and stay inside their parent", "[ui][access]")
{
    // outer1 / 구조 panel [nested1, nested2] / outer2 / 숨긴 라벨.
    // 구조는 접히므로 최상위 형제 줄은 [outer1, nested1, nested2, outer2]다.
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(make_note(u8"outer1", u8"앞"));
    auto inner { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"inner" }) };
    inner->add(make_note(u8"nested1", u8"안1"));
    inner->add(make_note(u8"nested2", u8"안2"));
    root->add(std::move(inner));
    root->add(make_note(u8"outer2", u8"뒤"));
    auto hidden { make_note(u8"hidden", u8"숨김") };
    hidden->set_visible(false);
    root->add(std::move(hidden));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };

    // 접기를 지나 한 줄이다 — 구조 경계에서 형제가 끊기지 않는다.
    REQUIRE(luil::access_sibling(tree, { kind_item, u8"outer1" }, true) == tree.find({ kind_item, u8"nested1" }));
    REQUIRE(luil::access_sibling(tree, { kind_item, u8"nested2" }, true) == tree.find({ kind_item, u8"outer2" }));
    REQUIRE(luil::access_sibling(tree, { kind_item, u8"nested1" }, false) == tree.find({ kind_item, u8"outer1" }));
    // 숨은 것은 줄에 서지 않는다 — 마지막 보이는 자리에서 다음은 없다.
    REQUIRE(luil::access_sibling(tree, { kind_item, u8"outer2" }, true) == nullptr);
    REQUIRE(luil::access_sibling(tree, { kind_item, u8"outer1" }, false) == nullptr);
    // 구조와 숨은 것과 없는 id는 형제 줄의 자리가 아니다.
    REQUIRE(luil::access_sibling(tree, { kind_panel, u8"inner" }, true) == nullptr);
    REQUIRE(luil::access_sibling(tree, { kind_item, u8"hidden" }, true) == nullptr);
    REQUIRE(luil::access_sibling(tree, { kind_item, u8"hidden" }, false) == nullptr);
    REQUIRE(luil::access_sibling(tree, { kind_item, u8"gone" }, true) == nullptr);

    // 접근 부모가 있는 자리는 그 안에서만 돈다 — 밖의 형제로 새지 않는다.
    auto grouped_root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    luil::group_config section_config { .owner = u8"advanced", .title = u8"고급", .toggle = noop_action(), .content_height = 20.0f };
    auto section { std::make_unique<luil::group_element>(std::move(section_config), make_note(u8"nested", u8"안쪽")) };
    grouped_root->add(std::move(section));
    grouped_root->add(make_note(u8"outer", u8"바깥"));
    const luil::ui_tree grouped { std::move(grouped_root) };

    const luil::ui_element_id group_id { luil::ui_element_kind::group, u8"advanced" };
    REQUIRE(luil::access_sibling(grouped, group_id, true) == grouped.find({ kind_item, u8"outer" }));
    REQUIRE(luil::access_sibling(grouped, { kind_item, u8"outer" }, false) == grouped.find(group_id));
    // 묶음 안의 이웃은 머리행이고, 끝에서 밖(outer)으로 넘어가지 않는다.
    REQUIRE(luil::access_sibling(grouped, { kind_item, u8"nested" }, false) == grouped.find({ luil::ui_element_kind::group_header, u8"advanced" }));
    REQUIRE(luil::access_sibling(grouped, { kind_item, u8"nested" }, true) == nullptr);
}

TEST_CASE("A duplicated id stands in the access row only once", "[ui][access]")
{
    // 형제 줄의 자리는 id로 되묻는다. 같은 id가 둘 서면 뒤의 것이 앞의 것의
    // 자리를 답해 "다음"이 제자리로 돌아오고, UIA 클라이언트의 자식 훑기가
    // 영영 끝나지 않는다. 줄에는 **id의 임자**만 선다 — `find`가 답하는 그것이다.
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(make_note(u8"first", u8"앞"));
    root->add(make_note(u8"twin", u8"쌍 앞"));
    root->add(make_note(u8"last", u8"뒤"));
    root->add(make_note(u8"twin", u8"쌍 뒤"));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };

    REQUIRE(tree.duplicate_ids().size() == 1u);
    const std::vector<const luil::ui_element*>& top { tree.access_top_level() };
    REQUIRE(top.size() == 3u);
    // 줄에 선 것은 첫 등록이다 — provider가 id로 되찾는 element와 같다.
    REQUIRE(top[1] == tree.find({ kind_item, u8"twin" }));

    // UIA 클라이언트의 자식 훑기다 (첫 자식 뒤로 형제를 잇는다). 끝에 닿아야 한다.
    std::vector<luil::ui_element_id> walked {};
    for (const luil::ui_element* step { top.front() }; step != nullptr && walked.size() <= top.size(); step = luil::access_sibling(tree, step->id(), true))
        walked.push_back(step->id());

    REQUIRE(walked.size() == 3u);
    REQUIRE(walked.back() == luil::ui_element_id { kind_item, u8"last" });
    // 뒤의 쌍은 줄에 없으니 그 자식들도 읽을 자리가 아니다.
    REQUIRE(luil::access_sibling(tree, { kind_item, u8"last" }, true) == nullptr);
}

TEST_CASE("An access snapshot flattens the collapsed tree in publish order", "[ui][access]")
{
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(make_note(u8"outer", u8"바깥"));
    luil::group_config section_config { .owner = u8"advanced", .title = u8"고급", .toggle = noop_action(), .content_height = 20.0f };
    root->add(std::make_unique<luil::group_element>(std::move(section_config), make_note(u8"nested", u8"안쪽")));
    auto hidden { make_note(u8"hidden", u8"숨김") };
    hidden->set_visible(false);
    root->add(std::move(hidden));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };

    // 접기 규칙 그대로다: root panel은 접히고, 숨긴 가지는 빠지며, 게시 순서로
    // 늘어선다. 부모 표식은 감싸는 접근 요소다 (빈 id면 표면 root).
    const luil::access_snapshot snapshot { luil::make_access_snapshot(tree) };
    REQUIRE(snapshot.entries.size() == 4u);
    REQUIRE(snapshot.entries[0].id.owner == u8"outer");
    REQUIRE(snapshot.entries[0].parent == luil::ui_element_id {});
    REQUIRE(snapshot.entries[1].id.owner == u8"advanced");
    REQUIRE(snapshot.entries[2].info.role == luil::access_role::button);
    REQUIRE(snapshot.entries[2].parent == snapshot.entries[1].id);
    REQUIRE(snapshot.entries[3].id.owner == u8"nested");
    REQUIRE(snapshot.entries[3].parent == snapshot.entries[1].id);

    // 빈 tree의 발행본도 비어 있다.
    REQUIRE(luil::make_access_snapshot(luil::ui_tree { nullptr }).entries.empty());
}

namespace {
    // 상태를 바꿔 가며 같은 화면을 두 번 짓는 도우미다 (frame마다 새 tree).
    [[nodiscard]] luil::ui_tree make_state_tree(const bool checked, const float volume, const bool collapsed, const std::u8string_view note)
    {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add(std::make_unique<luil::check_element>(luil::check_config { .owner = u8"alerts", .label = u8"알림", .checked = checked, .toggle = noop_action() }));
        root->add(std::make_unique<luil::slider_element>(luil::ui_element_id { kind_item, u8"volume" },
            luil::slider_config { .minimum = 0.0f, .maximum = 10.0f, .value = volume }));
        root->add(std::make_unique<luil::group_element>(luil::group_config { .owner = u8"advanced", .title = u8"고급", .collapsed = collapsed, .toggle = noop_action() }));
        root->add(make_note(u8"hint", note));
        return luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
    }
}

TEST_CASE("Snapshot diff reports each changed element once", "[ui][access]")
{
    const luil::access_snapshot before { luil::make_access_snapshot(make_state_tree(false, 3.0f, false, u8"안내")) };

    // 같은 발행본이면 알릴 것이 없다.
    REQUIRE(luil::diff_access_snapshots(before, luil::make_access_snapshot(make_state_tree(false, 3.0f, false, u8"안내"))).empty());

    // 네 요소가 각각 바뀌면 property 기록이 요소마다 하나씩이다 — 이전·현재
    // 정보의 짝이 실려, 어느 낱말이 바뀌었는지는 받는 쪽이 편다.
    const luil::access_snapshot after { luil::make_access_snapshot(make_state_tree(true, 7.0f, true, u8"다른 안내")) };
    const std::vector<luil::access_change> changes { luil::diff_access_snapshots(before, after) };
    REQUIRE(changes.size() == 4u);
    for (const luil::access_change& change : changes)
        REQUIRE(change.kind == luil::access_change_kind::property);
    REQUIRE(changes[0].id.owner == u8"alerts");
    REQUIRE(changes[0].previous.checked == false);
    REQUIRE(changes[0].current.checked == true);
    REQUIRE(changes[1].id.owner == u8"volume");
    REQUIRE(changes[1].previous.range->value == 3.0f);
    REQUIRE(changes[1].current.range->value == 7.0f);
    REQUIRE(changes[2].id.owner == u8"advanced");
    REQUIRE(changes[2].previous.expanded == true);
    REQUIRE(changes[2].current.expanded == false);
    REQUIRE(changes[3].id.owner == u8"hint");
    REQUIRE(changes[3].current.name == u8"다른 안내");
}

TEST_CASE("Snapshot diff turns a new selection into one selected record", "[ui][access]")
{
    const auto make_list_tree = [](const std::u8string_view selected) {
        luil::list_config config {};
        config.owner = u8"files";
        config.items = { { .key = u8"a", .label = u8"가" }, { .key = u8"b", .label = u8"나" } };
        config.selected = std::u8string { selected };
        config.select = [](const std::u8string&) { return luil::input_action {}; };
        return luil::make_arranged_tree(std::make_unique<luil::list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 48.0f }, 1.0f);
    };

    const luil::access_snapshot before { luil::make_access_snapshot(make_list_tree(u8"a")) };
    const luil::access_snapshot after { luil::make_access_snapshot(make_list_tree(u8"b")) };
    // 단일 선택이라 새로 골라진 항목의 알림 하나가 곧 그 사건이다 — 풀린 쪽(a)은
    // property로도 겹쳐 알리지 않는다.
    const std::vector<luil::access_change> changes { luil::diff_access_snapshots(before, after) };
    REQUIRE(changes.size() == 1u);
    REQUIRE(changes.front().kind == luil::access_change_kind::selected);
    REQUIRE(changes.front().id.owner == u8"b");

    // 고른 것이 하나도 없게 되면 풀린 항목이 알린다.
    const luil::access_snapshot none { luil::make_access_snapshot(make_list_tree(u8"")) };
    const std::vector<luil::access_change> cleared { luil::diff_access_snapshots(before, none) };
    REQUIRE(cleared.size() == 1u);
    REQUIRE(cleared.front().kind == luil::access_change_kind::removed_from_selection);
    REQUIRE(cleared.front().id.owner == u8"a");
}

TEST_CASE("Snapshot diff reports structure changes on the parent", "[ui][access]")
{
    const auto make_panel_tree = [](const bool with_extra) {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add(make_note(u8"first", u8"하나"));
        if (with_extra)
            root->add(make_note(u8"second", u8"둘"));
        luil::group_config section_config { .owner = u8"advanced", .title = u8"고급", .toggle = noop_action(), .content_height = 20.0f };
        root->add(std::make_unique<luil::group_element>(std::move(section_config), make_note(u8"nested", u8"안쪽")));
        return luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
    };

    // 최상위에 요소가 들면 표면 root(빈 id)의 structure 하나다.
    const luil::access_snapshot narrow { luil::make_access_snapshot(make_panel_tree(false)) };
    const luil::access_snapshot wide { luil::make_access_snapshot(make_panel_tree(true)) };
    const std::vector<luil::access_change> grown { luil::diff_access_snapshots(narrow, wide) };
    REQUIRE(grown.size() == 1u);
    REQUIRE(grown.front().kind == luil::access_change_kind::structure);
    REQUIRE(grown.front().id == luil::ui_element_id {});

    // 그룹이 접혀 내용이 사라지면 그 그룹의 property(펼침)와 structure가 함께
    // 난다 — 내용이 없어진 부모는 그룹이지 표면 root가 아니다.
    const auto make_group_tree = [](const bool collapsed) {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        luil::group_config section_config { .owner = u8"advanced", .title = u8"고급", .collapsed = collapsed, .toggle = noop_action(), .content_height = 20.0f };
        root->add(std::make_unique<luil::group_element>(std::move(section_config), make_note(u8"nested", u8"안쪽")));
        return luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
    };
    const std::vector<luil::access_change> collapsed {
        luil::diff_access_snapshots(luil::make_access_snapshot(make_group_tree(false)), luil::make_access_snapshot(make_group_tree(true))),
    };
    REQUIRE(collapsed.size() == 2u);
    REQUIRE(collapsed[0].kind == luil::access_change_kind::property);
    REQUIRE(collapsed[0].id.owner == u8"advanced");
    REQUIRE(collapsed[1].kind == luil::access_change_kind::structure);
    REQUIRE(collapsed[1].id == luil::ui_element_id { luil::ui_element_kind::group, u8"advanced" });
}

TEST_CASE("The point query hits read-only elements and stops at an absorbing surface", "[ui][access]")
{
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(make_note(u8"note", u8"안내"));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };

    // 상호작용 hit는 라벨을 지나치지만 접근 질의는 맞힌다 — 두 술어가 갈리는 지점이다.
    REQUIRE(tree.hit_test(50.0f, 50.0f) == nullptr);
    const luil::ui_element* const hit { luil::access_element_at(tree, 50.0f, 50.0f) };
    REQUIRE(hit != nullptr);
    REQUIRE(hit->id().owner == u8"note");

    // scrim이 흡수한 좌표를 그 아래에서 다시 찾지 않는다.
    auto covered { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    covered->add(make_note(u8"note", u8"안내"));
    auto scrim { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"scrim" }) };
    scrim->set_hit_opaque(true);
    covered->add(std::move(scrim));
    const luil::ui_tree blocked { luil::make_arranged_tree(std::move(covered), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };
    REQUIRE(luil::access_element_at(blocked, 50.0f, 50.0f) == nullptr);
}

TEST_CASE("The tree names the scroll container that can reveal an element", "[ui][access]")
{
    luil::scroll_area_config config {};
    config.owner = u8"log";
    config.content_height = 600.0f;
    config.scroll = [](const float delta) { return luil::make_app_action(access_delta_intent { delta }); };
    auto area { std::make_unique<luil::scroll_area_element>(std::move(config)) };
    auto column { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_panel, u8"rows" }, luil::stack_config {}) };
    column->add(make_note(u8"first", u8"첫 줄"), 20.0f);
    column->add(make_note(u8"last", u8"끝 줄"), 20.0f);
    area->set_content(std::move(column));

    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(make_note(u8"outside", u8"창 밖"));
    root->add(std::move(area));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };

    // 창 안의 것은 들일 자리가 있다. 창 자신은 자기를 자기 안으로 들일 수 없고,
    // 창 밖의 것은 애초에 그 창의 일이 아니다 — 셋이 갈려야 패턴을 옳게 내건다.
    const luil::ui_element* const inside { tree.scroll_container_of({ kind_item, u8"first" }) };
    REQUIRE(inside != nullptr);
    REQUIRE(inside->id().owner == u8"log");
    REQUIRE(tree.scroll_container_of(inside->id()) == nullptr);
    REQUIRE(tree.scroll_container_of({ kind_item, u8"outside" }) == nullptr);
    REQUIRE(tree.scroll_container_of({ kind_item, u8"없다" }) == nullptr);
}

TEST_CASE("A container takes its name from the access name, not a visible tooltip", "[ui][access]")
{
    // 목록·탭 막대·막대는 자기 글을 세우지 않는다. 이름을 주려고 툴팁을 달면
    // 화면에 글 상자가 뜨므로 화면에 뜨지 않는 이름의 자리를 따로 쓴다.
    luil::list_config config {};
    config.owner = u8"files";
    config.items = { { .key = u8"a", .label = u8"가" }, { .key = u8"b", .label = u8"나" } };
    config.select = [](const std::u8string&) { return luil::input_action {}; };
    config.scroll = [](const float delta) { return luil::make_app_action(access_delta_intent { delta }); };
    auto list { std::make_unique<luil::list_element>(std::move(config)) };
    list->set_access_name(u8"파일 목록");
    const luil::ui_element* const list_view { list.get() };

    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(std::move(list));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 24.0f }, 1.0f) };

    REQUIRE(list_view->accessibility().name == u8"파일 목록");
    REQUIRE(list_view->tooltip().empty());
    // 안의 막대는 앱이 손댈 수 없는 부품이라 목록의 이름을 물려받는다.
    const luil::ui_element* const bar { tree.find({ luil::ui_element_kind::list_scrollbar, u8"files" }) };
    REQUIRE(bar != nullptr);
    REQUIRE(bar->accessibility().name == u8"파일 목록");

    // 툴팁뿐이면 그것이 이름이다 (지금까지의 자리 — 넘침 버튼이 그렇게 읽힌다).
    luil::tab_bar_element tabs { { .owner = u8"docs", .items = { { u8"one", u8"하나" } }, .selected = u8"one" } };
    tabs.set_tooltip(u8"열린 문서");
    REQUIRE(tabs.accessibility().name == u8"열린 문서");
    // 전용 이름이 있으면 그것이 이긴다.
    tabs.set_access_name(u8"문서 탭");
    REQUIRE(tabs.accessibility().name == u8"문서 탭");
}

TEST_CASE("Elements that write no name of their own answer to the access name", "[ui][access]")
{
    // `accessibility()`를 재정의해도 이름의 원천은 `access_name()` 하나다. 자리마다 갈리면 앱이 어디에 적어야 할지 알 수 없다.
    const auto require_named = [](luil::ui_element& element) {
        element.set_tooltip(u8"툴팁");
        REQUIRE(element.accessibility().name == u8"툴팁");
        element.set_access_name(u8"전용 이름");
        REQUIRE(element.accessibility().name == u8"전용 이름");
    };

    SECTION("A slider")
    {
        luil::slider_element slider { luil::ui_element_id { kind_item, u8"volume" }, { .maximum = 10.0f, .value = 3.0f } };
        require_named(slider);
    }
    SECTION("A progress bar")
    {
        luil::progress_element progress { luil::ui_element_id { kind_item, u8"load" }, { .value = 0.5f } };
        require_named(progress);
    }
    SECTION("A split handle")
    {
        luil::split_handle_element handle { luil::ui_element_id { kind_item, u8"split" }, {} };
        require_named(handle);
    }
    SECTION("A grouped list")
    {
        luil::grouped_list_element list { { .owner = u8"history" }, std::vector<luil::list_group> {} };
        require_named(list);
    }
    SECTION("A menu")
    {
        const luil::menu_message_factory select { [](const std::u8string&) { return luil::input_action {}; } };
        luil::menu_element menu { { .owner = u8"context", .items = { { .key = u8"open", .label = u8"열기" } }, .select = select } };
        require_named(menu);
    }
}

TEST_CASE("A list is the scrolling window its rows are revealed in", "[ui][access]")
{
    luil::list_config config {};
    config.owner = u8"log";
    config.row_height = 20.0f;
    for (int index { 0 }; index < 10; ++index)
        config.items.push_back({ .key = u8"row" + std::u8string { static_cast<char8_t>(u8'0' + index) }, .label = u8"줄" });
    config.select = [](const std::u8string&) { return luil::input_action {}; };
    config.scroll = [](const float delta) { return luil::make_app_action(access_delta_intent { delta }); };
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(std::make_unique<luil::list_element>(std::move(config)));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 60.0f }, 1.0f) };

    // 흘릴 것이 있으면 목록이 그 창이다 — 화면 밖으로 밀린 행에 "이 자리를
    // 화면에 들여라"가 설 자리가 생긴다.
    const luil::ui_element* const container { tree.scroll_container_of({ luil::ui_element_kind::list_row, u8"row9" }) };
    REQUIRE(container != nullptr);
    REQUIRE(container->id().kind == luil::ui_element_kind::list);
    REQUIRE(container->scroll() != nullptr);
    // 마지막 행을 들이려면 실제로 흘려야 한다 (이미 보이면 빈 목록이다).
    // 값도 함께 못 박는다 — 창이 60이고 마지막 행의 아래가 200이라 140을 흘려야
    // 그 행의 아래가 창의 아래에 닿는다. 목록이 자기 bounds로 다시 재면 여기가
    // 어긋난다 (`list_element::scroll_delta_to_reveal`).
    REQUIRE(delta_of(luil::route_reveal(tree, { luil::ui_element_kind::list_row, u8"row9" })) == 140.0f);
    REQUIRE(luil::route_reveal(tree, { luil::ui_element_kind::list_row, u8"row0" }).empty());

    // **그 창의 막대는 그 창의 내용이 아니다.** 배치로는 목록 안이지만 자기를
    // 자기 안으로 들이라는 명령은 없는 일이다.
    REQUIRE(luil::access_scroll_item(tree, { luil::ui_element_kind::list_row, u8"row9" }));
    REQUIRE(luil::access_scroll_item(tree, { luil::ui_element_kind::list_scrollbar, u8"log" }) == false);

    // 흘릴 것이 없는 짧은 목록은 임자가 아니다 (휠이 거기서 죽지 않는다).
    luil::list_config short_config {};
    short_config.owner = u8"short";
    short_config.row_height = 20.0f;
    short_config.items = { { .key = u8"only", .label = u8"하나" } };
    short_config.select = [](const std::u8string&) { return luil::input_action {}; };
    short_config.scroll = [](const float delta) { return luil::make_app_action(access_delta_intent { delta }); };
    auto short_root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    short_root->add(std::make_unique<luil::list_element>(std::move(short_config)));
    const luil::ui_tree short_tree { luil::make_arranged_tree(std::move(short_root), { 0.0f, 0.0f, 200.0f, 60.0f }, 1.0f) };
    REQUIRE(short_tree.scroll_container_of({ luil::ui_element_kind::list_row, u8"only" }) == nullptr);
}

TEST_CASE("An inner bar its own list cannot reveal is still the outer window's item", "[ui][access]")
{
    // 짧은 목록은 스스로 창이 아니다. 그 막대를 화면에 들이는 것은 바깥 영역의
    // 일이라, 역할만 보고 막대를 통째로 거르면 그 자리를 함께 잃는다.
    luil::list_config inner {};
    inner.owner = u8"short";
    inner.row_height = 20.0f;
    inner.items = { { .key = u8"only", .label = u8"하나" } };
    inner.select = [](const std::u8string&) { return luil::input_action {}; };
    inner.scroll = [](const float) { return luil::make_app_action(access_intent { u8"list" }); };
    // 넘치지 않는 목록은 기본값에서 막대를 숨긴다. 막대가 서는 모양을 보려면 자리를 지키게 한다.
    inner.bar = luil::scrollbar_visibility::always;

    luil::scroll_area_config page {};
    page.owner = u8"page";
    page.content_height = 400.0f;
    page.scroll = [](const float) { return luil::make_app_action(access_intent { u8"area" }); };
    auto area { std::make_unique<luil::scroll_area_element>(std::move(page)) };
    area->set_content(std::make_unique<luil::list_element>(std::move(inner)));

    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(std::move(area));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };

    // 영역이 자기 안에 세운 막대는 자기를 자기 안으로 들일 수 없다.
    REQUIRE(luil::access_scroll_item(tree, { luil::ui_element_kind::scroll_area_bar, u8"page" }) == false);
    // 목록의 막대는 그 영역의 내용이다 — 영역이 그 자리를 화면에 들일 수 있다.
    REQUIRE(luil::access_scroll_item(tree, { luil::ui_element_kind::list_scrollbar, u8"short" }));

    // 휠도 같은 답이다. 짧은 목록에서 죽지 않고 바깥 판이 그대로 굴러간다.
    REQUIRE(tag_of(luil::route_wheel(tree, 100.0f, 50.0f, 1.0f)) == u8"area");
}

TEST_CASE("Outside a trap, what the pointer can reach stays reachable", "[ui][access]")
{
    // 앱의 modal은 자기가 받은 자리만 덮는다. 그 위에 남는 캡션 단추는 사람이
    // 그대로 누르므로 보조 기술도 누를 수 있어야 한다 — 가둠만 보고 거절하면
    // "보조 기술로 할 수 있는 일은 사람이 할 수 있는 일의 부분집합"이 거꾸로 선다.
    // 겹치지 않는 두 칸으로 나눈다 — 캡션 줄과 그 아래의 dialog다.
    auto root { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_panel, u8"root" }, luil::stack_config {}) };
    auto caption { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"close" }, luil::text_button_config { .text = u8"닫기" }) };
    caption->set_action(luil::ui_trigger::left_click, tagged_action(u8"close"));
    root->add(std::move(caption), 20.0f);
    auto dialog { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"dialog" }) };
    dialog->set_focus_trap(true);
    dialog->set_hit_opaque(true);
    auto inside { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"ok" }, luil::text_button_config { .text = u8"확인" }) };
    inside->set_action(luil::ui_trigger::left_click, tagged_action(u8"ok"));
    dialog->add(std::move(inside));
    root->add(std::move(dialog), 80.0f);

    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };
    REQUIRE(luil::access_reachable(tree, { kind_item, u8"ok" }));
    // 가둠 밖이지만 scrim이 덮지 않는 자리라 여전히 손이 닿는다.
    REQUIRE(luil::access_reachable(tree, { kind_item, u8"close" }));
}

TEST_CASE("A trap refuses only what it actually covers", "[ui][access]")
{
    // scrim이 오른쪽만 덮는다. 「절반」은 왼쪽 끝이 드러나고 「묻힘」은 통째로
    // 잠긴다 — 사람의 손이 그렇게 갈리므로 보조 기술도 그렇게 갈려야 한다.
    auto root { std::make_unique<test_canvas>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto half { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"half" }, luil::text_button_config { .text = u8"절반" }) };
    half->set_action(luil::ui_trigger::left_click, tagged_action(u8"half"));
    root->add(std::move(half), { 0.0f, 0.0f, 100.0f, 20.0f });
    auto buried { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"buried" }, luil::text_button_config { .text = u8"묻힘" }) };
    buried->set_action(luil::ui_trigger::left_click, tagged_action(u8"buried"));
    root->add(std::move(buried), { 120.0f, 0.0f, 40.0f, 20.0f });

    // 누르면 그대로 통과하는 이름표를 단추 위에 덮는다. 좌표 질의는 역할이 있는
    // 것에서 멈추므로, 그것으로 물으면 사람이 누르는 단추를 보조 기술만 거절한다.
    auto under { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"under" }, luil::text_button_config { .text = u8"아래" }) };
    under->set_action(luil::ui_trigger::left_click, tagged_action(u8"under"));
    root->add(std::move(under), { 0.0f, 40.0f, 40.0f, 20.0f });
    root->add(make_note(u8"veil", u8"읽기 전용"), { 0.0f, 40.0f, 40.0f, 20.0f });

    auto dialog { std::make_unique<test_canvas>(luil::ui_element_id { kind_panel, u8"dialog" }) };
    dialog->set_focus_trap(true);
    auto scrim { std::make_unique<test_canvas>(luil::ui_element_id { kind_panel, u8"scrim" }) };
    scrim->set_hit_opaque(true);
    dialog->add(std::move(scrim), { 50.0f, 0.0f, 150.0f, 100.0f });
    root->add(std::move(dialog), { 0.0f, 0.0f, 200.0f, 100.0f });

    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };
    // 왼쪽 끝이 드러났으므로 사람은 누를 수 있다.
    REQUIRE(luil::access_reachable(tree, { kind_item, u8"half" }));
    // 통째로 덮인 것은 여전히 거절이다.
    REQUIRE(luil::access_reachable(tree, { kind_item, u8"buried" }) == false);
    // 이름표는 hit을 흡수하지 않으므로 가림이 아니다.
    REQUIRE(tree.find({ kind_item, u8"veil" })->accessibility().role == luil::access_role::static_text);
    REQUIRE(luil::access_reachable(tree, { kind_item, u8"under" }));
}

namespace {
    [[nodiscard]] std::unique_ptr<luil::text_button_element> make_access_button(const std::u8string_view owner)
    {
        auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, std::u8string { owner } }, luil::text_button_config { .text = std::u8string { owner } }) };
        button->set_action(luil::ui_trigger::left_click, tagged_action(std::u8string { owner }));
        return button;
    }

    // 제목 줄(닫기 단추와 제목) 아래를 modal dialog가 덮는 창이다. 내용에는 단추, 역할 있는 묶음, 상태 글이 있고 dialog 위에는
    // 알림 판이 뜬다.
    [[nodiscard]] luil::ui_tree make_access_modal_window(const bool open, const bool editing = false)
    {
        auto root { std::make_unique<test_canvas>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add(make_access_button(u8"close"), { 360.0f, 0.0f, 40.0f, 30.0f });
        root->add(make_note(u8"title", u8"제목"), { 0.0f, 0.0f, 100.0f, 30.0f });
        // 위 절반은 modal의 자리 밖이라 드러난다.
        root->add(make_access_button(u8"edge"), { 0.0f, 20.0f, 100.0f, 20.0f });
        auto group { std::make_unique<test_canvas>(luil::ui_element_id { kind_panel, u8"group" }) };
        group->set_access_role(luil::access_role::group);
        group->add(make_access_button(u8"behind"), { 0.0f, 40.0f, 100.0f, 30.0f });
        root->add(std::move(group), { 0.0f, 40.0f, 100.0f, 30.0f });
        auto status { make_note(u8"status", u8"저장했습니다") };
        status->set_live_region(luil::access_live::polite);
        root->add(std::move(status), { 0.0f, 280.0f, 400.0f, 20.0f });
        if (open)
        {
            auto modal { std::make_unique<luil::modal_host_element>(luil::modal_host_config { .owner = u8"confirm", .name = u8"확인", .content_width = 200.0f, .content_height = 100.0f }) };
            auto content { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"content" }) };
            content->add(make_access_button(u8"inside"));
            if (editing)
            {
                // 초점만 가두는 것이 dialog 안에 선다.
                auto editor { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"editor" }) };
                editor->set_focus_trap(true);
                editor->add(make_access_button(u8"field"));
                content->add(std::move(editor));
            }
            modal->set_content(std::move(content));
            root->add(std::move(modal), { 0.0f, 30.0f, 400.0f, 270.0f });
            auto above { make_access_button(u8"above") };
            root->add(std::move(above), { 300.0f, 250.0f, 90.0f, 40.0f });
        }
        return luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 400.0f, 300.0f }, 1.0f);
    }

    [[nodiscard]] std::vector<std::u8string> owners_of(const std::vector<const luil::ui_element*>& elements)
    {
        std::vector<std::u8string> owners {};
        for (const luil::ui_element* const element : elements)
            owners.push_back(element->id().owner);
        return owners;
    }
}

TEST_CASE("A modal takes what it covers out of the access tree", "[ui][access][modal]")
{
    const luil::ui_tree tree { make_access_modal_window(true) };

    // 덮이지 않은 제목 줄, 일부가 드러난 단추, dialog, 그 위에 뜬 것만 남는다. 역할 있는 묶음도 읽을 자식이 없으면 빠진다.
    REQUIRE(owners_of(tree.access_top_level()) == std::vector<std::u8string> { u8"close", u8"title", u8"edge", u8"confirm", u8"above" });
    for (const std::u8string_view owner : { std::u8string_view { u8"behind" }, std::u8string_view { u8"group" }, std::u8string_view { u8"status" } })
    {
        const luil::ui_element_id id { owner == u8"group" ? kind_panel : kind_item, std::u8string { owner } };
        CAPTURE(std::string { owner.begin(), owner.end() });
        REQUIRE(tree.access_contains(id) == false);
        REQUIRE(luil::access_reachable(tree, id) == false);
        REQUIRE(luil::access_sibling(tree, id, true) == nullptr);
        REQUIRE(luil::access_focus_target(tree, id) == luil::ui_element_id {});
        // 화면에는 그대로 있다. 접근 tree만 달라진다.
        REQUIRE(tree.visibly_contains(id));
    }
    // 형제 줄은 빠진 것을 건너 이어진다.
    REQUIRE(luil::access_sibling(tree, { kind_item, u8"edge" }, true) == tree.find({ luil::ui_element_kind::modal_host, u8"confirm" }));
    REQUIRE(luil::access_reachable(tree, { kind_item, u8"close" }));
    REQUIRE(luil::access_reachable(tree, { kind_item, u8"inside" }));
    REQUIRE(luil::access_reachable(tree, { kind_item, u8"above" }));
    // 좌표 질의도 같은 답이다.
    REQUIRE(luil::access_element_at(tree, 50.0f, 60.0f) == nullptr);
    REQUIRE(luil::access_element_at(tree, 380.0f, 10.0f) == tree.find({ kind_item, u8"close" }));

    // 발행본은 탐색과 같은 줄이다.
    std::vector<std::u8string> published {};
    for (const luil::access_snapshot_entry& entry : luil::make_access_snapshot(tree).entries)
        published.push_back(entry.id.owner);
    REQUIRE(published == std::vector<std::u8string> { u8"close", u8"title", u8"edge", u8"confirm", u8"inside", u8"above" });
}

TEST_CASE("Opening and closing a modal is a structure change", "[ui][access][modal]")
{
    const luil::access_snapshot closed { luil::make_access_snapshot(make_access_modal_window(false)) };
    const luil::access_snapshot open { luil::make_access_snapshot(make_access_modal_window(true)) };

    const auto has = [](const std::vector<luil::access_change>& changes, const luil::access_change_kind kind, const luil::ui_element_id& id) {
        for (const luil::access_change& change : changes)
            if (change.kind == kind && change.id == id)
                return true;
        return false;
    };
    const std::vector<luil::access_change> opened { luil::diff_access_snapshots(closed, open) };
    REQUIRE(has(opened, luil::access_change_kind::structure, {}));
    REQUIRE(has(opened, luil::access_change_kind::live_region, { kind_item, u8"status" }) == false);

    // 닫히면 뒤의 live region은 새로 선 것처럼 다시 알린다.
    const std::vector<luil::access_change> reopened { luil::diff_access_snapshots(open, closed) };
    REQUIRE(has(reopened, luil::access_change_kind::structure, {}));
    REQUIRE(has(reopened, luil::access_change_kind::live_region, { kind_item, u8"status" }));
}

TEST_CASE("A keyboard trap inside a modal does not bring the page back", "[ui][access][modal]")
{
    const luil::ui_tree tree { make_access_modal_window(true, true) };
    REQUIRE(tree.focus_trap() == tree.find({ kind_panel, u8"editor" }));
    REQUIRE(tree.access_contains({ kind_item, u8"behind" }) == false);
    REQUIRE(tree.access_contains({ kind_panel, u8"group" }) == false);
    REQUIRE(tree.access_contains({ kind_item, u8"status" }) == false);
    REQUIRE(tree.access_contains({ kind_item, u8"field" }));
    REQUIRE(tree.access_contains({ kind_item, u8"close" }));
}

TEST_CASE("A trap that does not block the pointer leaves the rest readable", "[ui][access][modal]")
{
    // 표의 칸 편집기처럼 초점만 가두는 것은 뒤를 막지 않는다.
    auto root { std::make_unique<test_canvas>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(make_note(u8"label", u8"이름표"), { 0.0f, 0.0f, 100.0f, 20.0f });
    root->add(make_note(u8"under", u8"편집 중인 칸"), { 0.0f, 20.0f, 100.0f, 20.0f });
    auto editor { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"editor" }) };
    editor->set_focus_trap(true);
    editor->add(make_access_button(u8"field"));
    root->add(std::move(editor), { 0.0f, 20.0f, 100.0f, 20.0f });

    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };
    REQUIRE(owners_of(tree.access_top_level()) == std::vector<std::u8string> { u8"label", u8"under", u8"field" });
}

TEST_CASE("Rows scrolled out behind a modal leave with the list that holds them", "[ui][access][modal]")
{
    auto root { std::make_unique<test_canvas>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto list { std::make_unique<test_canvas>(luil::ui_element_id { kind_panel, u8"list" }) };
    list->set_clip_children(true);
    list->add(make_access_button(u8"shown"), { 0.0f, 20.0f, 100.0f, 20.0f });
    list->add(make_access_button(u8"scrolled"), { 0.0f, 200.0f, 100.0f, 20.0f });
    root->add(std::move(list), { 0.0f, 20.0f, 100.0f, 40.0f });
    auto modal { std::make_unique<luil::modal_host_element>(luil::modal_host_config { .owner = u8"confirm" }) };
    root->add(std::move(modal), { 0.0f, 0.0f, 200.0f, 100.0f });

    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };
    REQUIRE(tree.access_contains({ kind_item, u8"shown" }) == false);
    REQUIRE(tree.access_contains({ kind_item, u8"scrolled" }) == false);
    REQUIRE(owners_of(tree.access_top_level()) == std::vector<std::u8string> { u8"confirm" });
}

TEST_CASE("Content that overflows the window is judged by the part inside it", "[ui][access][modal]")
{
    // 덮개는 창만큼만 크다. 창 밖으로 나간 부분은 사람이 볼 수도 누를 수도 없다.
    const auto build = [](const float top) {
        auto root { std::make_unique<test_canvas>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add(make_access_button(u8"inside"), { 10.0f, 40.0f, 80.0f, 30.0f });
        root->add(make_access_button(u8"wide"), { 350.0f, 40.0f, 120.0f, 30.0f });
        root->add(make_access_button(u8"below"), { 10.0f, 310.0f, 80.0f, 30.0f });
        root->add(make_access_button(u8"title"), { 350.0f, 0.0f, 120.0f, 30.0f });
        root->add(make_access_button(u8"beside"), { 410.0f, 0.0f, 40.0f, 30.0f });
        // 창 아래로 넘친 목록이다. 걸친 행도 창 안쪽만 견준다.
        auto list { std::make_unique<test_canvas>(luil::ui_element_id { kind_panel, u8"list" }) };
        list->set_clip_children(true);
        list->add(make_access_button(u8"crossing"), { 200.0f, 290.0f, 100.0f, 20.0f });
        list->add(make_access_button(u8"sunk"), { 200.0f, 320.0f, 100.0f, 20.0f });
        root->add(std::move(list), { 200.0f, 200.0f, 100.0f, 200.0f });
        if (top < 300.0f)
        {
            auto modal { std::make_unique<luil::modal_host_element>(luil::modal_host_config { .owner = u8"confirm" }) };
            root->add(std::move(modal), { 0.0f, top, 400.0f, 300.0f - top });
        }
        return luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 400.0f, 300.0f }, 1.0f);
    };

    // 덮는 것이 없으면 넘친 것도 모두 읽는다.
    REQUIRE(owners_of(build(300.0f).access_top_level()) == std::vector<std::u8string> { u8"inside", u8"wide", u8"below", u8"title", u8"beside", u8"crossing", u8"sunk" });

    const luil::ui_tree whole { build(0.0f) };
    REQUIRE(owners_of(whole.access_top_level()) == std::vector<std::u8string> { u8"confirm" });
    REQUIRE(luil::access_reachable(whole, { kind_item, u8"wide" }) == false);
    REQUIRE(luil::access_reachable(whole, { kind_item, u8"below" }) == false);

    // 제목 줄이 드러난 창이다. 완전히 나간 것은 가장 가까운 창 가장자리가 덮였는지를 따른다.
    const luil::ui_tree partial { build(30.0f) };
    REQUIRE(owners_of(partial.access_top_level()) == std::vector<std::u8string> { u8"title", u8"beside", u8"confirm" });
    REQUIRE(luil::access_reachable(partial, { kind_item, u8"title" }));
}

TEST_CASE("A small panel in a keyboard trap does not take overflowing content away", "[ui][access][modal]")
{
    auto root { std::make_unique<test_canvas>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(make_access_button(u8"below"), { 10.0f, 110.0f, 80.0f, 30.0f });
    root->add(make_access_button(u8"covered"), { 110.0f, 20.0f, 20.0f, 20.0f });
    auto editor { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"editor" }) };
    editor->set_focus_trap(true);
    editor->set_hit_opaque(true);
    editor->add(make_access_button(u8"field"));
    root->add(std::move(editor), { 100.0f, 10.0f, 80.0f, 40.0f });

    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f) };
    REQUIRE(owners_of(tree.access_top_level()) == std::vector<std::u8string> { u8"below", u8"field" });
}

namespace {
    struct access_day_intent
    {
        std::chrono::year_month_day day {};
    };

    [[nodiscard]] std::chrono::year_month_day access_date(const unsigned month, const unsigned day)
    {
        return { std::chrono::year { 2026 }, std::chrono::month { month }, std::chrono::day { day } };
    }

    // 2026년 11월, 고른 날 3일, 오늘 5일, 커서 10일이다. 주말과 20일 뒤는 고를 수 없다.
    [[nodiscard]] luil::calendar_config access_calendar_config()
    {
        luil::calendar_config config {};
        config.owner = u8"trip";
        config.value = access_date(11, 3);
        config.cursor = access_date(11, 10);
        config.today = access_date(11, 5);
        config.bounds = { std::nullopt, access_date(11, 20) };
        config.available = [](const std::chrono::year_month_day day) {
            const std::chrono::weekday weekday { std::chrono::sys_days { day } };
            return weekday != std::chrono::Saturday && weekday != std::chrono::Sunday;
        };
        config.select = [](const std::chrono::year_month_day day) { return luil::make_app_action(access_day_intent { day }); };
        config.move_to = [](const std::chrono::year_month_day) { return luil::input_action {}; };
        return config;
    }
}

TEST_CASE("A calendar is a group over two buttons and a list of 42 days", "[ui][access][calendar]")
{
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(std::make_unique<luil::calendar_element>(access_calendar_config()));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 300.0f, 400.0f }, 1.0f) };

    const luil::access_snapshot snapshot { luil::make_access_snapshot(tree) };
    REQUIRE(snapshot.entries.size() == 46u);
    const luil::ui_element_id calendar { luil::ui_element_kind::calendar, u8"trip" };
    const luil::ui_element_id grid { luil::ui_element_kind::calendar_grid, u8"trip" };
    REQUIRE(snapshot.entries[0].id == calendar);
    REQUIRE(snapshot.entries[0].info == luil::access_info { .role = luil::access_role::group, .name = u8"달력" });
    REQUIRE(snapshot.entries[1].info == luil::access_info { .role = luil::access_role::button, .name = u8"이전 달", .help = u8"이전 달" });
    REQUIRE(snapshot.entries[1].parent == calendar);
    REQUIRE(snapshot.entries[2].info == luil::access_info { .role = luil::access_role::button, .name = u8"다음 달", .enabled = false, .help = u8"다음 달" });
    REQUIRE(snapshot.entries[3].id == grid);
    REQUIRE(snapshot.entries[3].parent == calendar);
    REQUIRE(snapshot.entries[3].info == luil::access_info { .role = luil::access_role::list, .name = u8"2026년 11월" });
    for (std::size_t index { 4 }; index < snapshot.entries.size(); ++index)
    {
        REQUIRE(snapshot.entries[index].parent == grid);
        REQUIRE(snapshot.entries[index].info.role == luil::access_role::list_item);
    }

    // 1일이 첫 칸이라 n일은 n + 3번째 줄이다. 고른 날만 `selected`이고 꼬리는 오늘, 고를 수 없음 순이다.
    const auto day_info = [&snapshot](const std::size_t day) { return snapshot.entries[day + 3u].info; };
    REQUIRE(day_info(3) == luil::access_info { .role = luil::access_role::list_item, .name = u8"2026년 11월 3일 화요일", .selected = true });
    REQUIRE(day_info(4) == luil::access_info { .role = luil::access_role::list_item, .name = u8"2026년 11월 4일 수요일", .selected = false });
    REQUIRE(day_info(5).name == u8"2026년 11월 5일 목요일, 오늘");
    REQUIRE(day_info(7).name == u8"2026년 11월 7일 토요일, 고를 수 없음");
    REQUIRE(day_info(23).name == u8"2026년 11월 23일 월요일, 고를 수 없음");
    // 이웃 달의 날도 항목이다. 끝 칸은 12월 12일이다.
    REQUIRE(snapshot.entries.back().info.name == u8"2026년 12월 12일 토요일, 고를 수 없음");

    // 앱이 준 글이 기본 문구를 덮는다. 꼬리의 차례와 쉼표는 요소의 것이다.
    luil::calendar_config custom { access_calendar_config() };
    custom.text.name = u8"trip";
    custom.text.today = u8"today";
    custom.text.unavailable = u8"blocked";
    custom.text.previous_month = u8"back";
    custom.text.month_title = [](const std::chrono::year_month) { return std::u8string { u8"Nov" }; };
    custom.text.day_name = [](const std::chrono::year_month_day day) { return luil::format_iso_date(day); };
    custom.today = access_date(11, 7);
    const luil::calendar_element named { custom };
    REQUIRE(named.accessibility().name == u8"trip");
    REQUIRE(named.children()[0]->accessibility().name == u8"back");
    REQUIRE(named.children()[2]->accessibility().name == u8"Nov");
    REQUIRE(named.children()[2]->children()[6]->accessibility().name == u8"2026-11-07, today, blocked");
}

TEST_CASE("The calendar and the date field read in the library language", "[ui][access][calendar][i18n]")
{
    const luil_test::text_languages_guard guard {};
    guard.use(u8"en");

    const luil::calendar_element calendar { access_calendar_config() };
    CHECK(calendar.accessibility().name == u8"Calendar");
    CHECK(calendar.children()[0]->accessibility().name == u8"Previous month");
    CHECK(calendar.children()[1]->accessibility().name == u8"Next month");
    const luil::ui_element& grid { *calendar.children()[2] };
    CHECK(grid.accessibility().name == u8"November 2026");
    // 1일이 첫 칸이다. 요일 줄은 그림이라 접근 이름이 없고, 꼬리는 요소가 쉼표로 잇는다.
    CHECK(grid.children()[2]->accessibility().name == u8"Tuesday, November 3, 2026");
    CHECK(grid.children()[4]->accessibility().name == u8"Thursday, November 5, 2026, Today");
    CHECK(grid.children()[6]->accessibility().name == u8"Saturday, November 7, 2026, Unavailable");

    luil::date_field_config field {};
    field.owner = u8"due";
    field.value = access_date(11, 3);
    const luil::date_field_element chosen { field };
    CHECK(chosen.accessibility().name == u8"Date");
    CHECK(chosen.accessibility().value == u8"November 3, 2026");

    guard.use(u8"ko");
    const luil::calendar_element korean { access_calendar_config() };
    CHECK(korean.accessibility().name == u8"달력");
    CHECK(korean.children()[2]->accessibility().name == u8"2026년 11월");
    CHECK(luil::date_field_element { field }.accessibility().value == u8"2026년 11월 3일");
}

TEST_CASE("Selecting a day plans its click and an already chosen day does nothing", "[ui][access][calendar]")
{
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(std::make_unique<luil::calendar_element>(access_calendar_config()));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 300.0f, 400.0f }, 1.0f) };
    const auto day_of = [&tree](const unsigned day) {
        const luil::ui_element* const found { tree.find(luil::calendar_element::day_id(u8"trip", access_date(11, day))) };
        REQUIRE(found != nullptr);
        return found;
    };

    // 이미 고른 날이면 할 일이 없다.
    const std::optional<std::vector<luil::input_action>> chosen { luil::plan_access_request(*day_of(3), { luil::access_command::select }) };
    REQUIRE(chosen.has_value());
    REQUIRE(chosen->empty());
    // 다른 날은 클릭이다. 커서가 아닌 날이라 커서를 먼저 옮기고 고른다.
    const std::optional<std::vector<luil::input_action>> picked { luil::plan_access_request(*day_of(12), { luil::access_command::select }) };
    REQUIRE(picked.has_value());
    REQUIRE(picked->size() == 2u);
    const auto* const message { std::get_if<luil::app_message>(&picked->back()) };
    REQUIRE(message != nullptr);
    REQUIRE(message->get<access_day_intent>() != nullptr);
    REQUIRE(message->get<access_day_intent>()->day == access_date(11, 12));
    // 고를 수 없는 날은 클릭이 없다.
    REQUIRE(day_of(7)->action(luil::ui_trigger::left_click) == nullptr);
}

namespace {
    struct access_tip_intent
    {
    };

    // 제목·본문·설명 있는 그림·두 단추·닫기가 다 있는 안내 풍선이다. 그림은 2x1 픽셀이다.
    [[nodiscard]] luil::teaching_tip_config access_tip_config()
    {
        const std::array<std::uint8_t, 8> pixels { 255, 0, 0, 255, 0, 0, 255, 255 };
        luil::teaching_tip_config config {};
        config.owner = u8"tip";
        config.title = u8"New";
        config.body = u8"Body text";
        config.image = luil::image_config { .image = luil::make_rgba_image(2, 1, pixels), .description = u8"Picture" };
        config.primary = luil::teaching_tip_button { u8"Try", luil::make_message_action(access_tip_intent {}) };
        config.secondary = luil::teaching_tip_button { u8"Later", luil::make_message_action(access_tip_intent {}) };
        config.dismiss = [](const luil::teaching_tip_dismiss_reason) { return luil::make_app_action(access_tip_intent {}); };
        return config;
    }
}

TEST_CASE("A teaching tip is a dialog or a pane over its body text, its picture and its buttons", "[ui][access][teaching-tip]")
{
    for (const bool modal : { true, false })
    {
        CAPTURE(modal);
        luil::teaching_tip_config config { access_tip_config() };
        config.modal = modal;
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add(std::make_unique<luil::teaching_tip_element>(std::move(config)));
        const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f) };

        // 덮개는 접근 tree에 서지 않는다. 몸은 본문 글이고 그림과 단추는 그 아래다.
        const luil::access_snapshot snapshot { luil::make_access_snapshot(tree) };
        const luil::ui_element_id tip { luil::ui_element_kind::teaching_tip, u8"tip" };
        const luil::ui_element_id body { luil::ui_element_kind::teaching_tip_body, u8"tip" };
        REQUIRE(snapshot.entries.size() == 6u);
        REQUIRE(snapshot.entries[0].id == tip);
        REQUIRE(snapshot.entries[0].info == luil::access_info { .role = modal ? luil::access_role::dialog : luil::access_role::pane, .name = u8"New" });
        REQUIRE(snapshot.entries[1].id == body);
        REQUIRE(snapshot.entries[1].parent == tip);
        REQUIRE(snapshot.entries[1].info == luil::access_info { .role = luil::access_role::static_text, .name = u8"Body text" });
        REQUIRE(snapshot.entries[2].info == luil::access_info { .role = luil::access_role::image, .name = u8"Picture" });
        REQUIRE(snapshot.entries[2].parent == body);
        REQUIRE(snapshot.entries[3].id == luil::teaching_tip_element::close_id(u8"tip"));
        REQUIRE(snapshot.entries[3].info == luil::access_info { .role = luil::access_role::button, .name = u8"닫기", .help = u8"닫기" });
        REQUIRE(snapshot.entries[4].info == luil::access_info { .role = luil::access_role::button, .name = u8"Try" });
        REQUIRE(snapshot.entries[5].info == luil::access_info { .role = luil::access_role::button, .name = u8"Later" });
        for (std::size_t index { 3 }; index < snapshot.entries.size(); ++index)
            REQUIRE(snapshot.entries[index].parent == body);
    }
}

TEST_CASE("A teaching tip is named by its name, then its title, then the default word", "[ui][access][teaching-tip]")
{
    luil::teaching_tip_config config { access_tip_config() };
    config.name = u8"Tip";
    REQUIRE(luil::teaching_tip_element { config }.accessibility().name == u8"Tip");
    config.name.clear();
    REQUIRE(luil::teaching_tip_element { config }.accessibility().name == u8"New");
    config.title.clear();
    REQUIRE(luil::teaching_tip_element { config }.accessibility().name == u8"안내");

    // 본문이 없으면 몸은 구조다. 설명 없는 그림은 장식이라 읽히지 않는다. 닫기 이름은 앱이 덮을 수 있다.
    config.body.clear();
    config.image->description.clear();
    config.close_tooltip = u8"Dismiss";
    auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    root->add(std::make_unique<luil::teaching_tip_element>(std::move(config)));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f) };
    REQUIRE(tree.find({ luil::ui_element_kind::teaching_tip_body, u8"tip" })->accessibility().role == luil::access_role::none);
    const luil::access_snapshot snapshot { luil::make_access_snapshot(tree) };
    REQUIRE(snapshot.entries.size() == 4u);
    REQUIRE(snapshot.entries[1].id == luil::teaching_tip_element::close_id(u8"tip"));
    REQUIRE(snapshot.entries[1].parent == luil::ui_element_id { luil::ui_element_kind::teaching_tip, u8"tip" });
    REQUIRE(snapshot.entries[1].info.name == u8"Dismiss");
    REQUIRE(tree.find(luil::teaching_tip_element::close_id(u8"tip"))->tooltip() == u8"Dismiss");
}

TEST_CASE("Access info carries enabled, tooltip help, and the live setting", "[ui][access]")
{
    luil::text_button_element button { luil::ui_element_id { kind_item, u8"send" }, { .text = u8"보내기" } };
    button.set_enabled(false);
    button.set_tooltip(u8"받는 사람이 없습니다");
    const luil::access_info info { luil::access_info_of(button) };
    REQUIRE(info.enabled == false);
    REQUIRE(info.help == u8"받는 사람이 없습니다");
    REQUIRE(info.live == luil::access_live::off);

    // 상태 글을 바꾸는 요소는 live region으로 둔다. 경고 역할은 정하지 않아도 끊고 읽는다.
    auto status { make_note(u8"status", u8"준비") };
    status->set_live_region(luil::access_live::polite);
    REQUIRE(luil::access_info_of(*status).live == luil::access_live::polite);
    const luil::toast_element toast { luil::toast_config { .text = u8"저장하지 못했습니다" } };
    REQUIRE(luil::access_info_of(toast).live == luil::access_live::assertive);
}

namespace {
    // 활성·도움말·live region 글을 바꿔 가며 같은 화면을 짓는다.
    [[nodiscard]] luil::ui_tree make_live_tree(const bool enabled, const std::u8string_view reason, const std::u8string_view status, const bool with_alert)
    {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"send" }, luil::text_button_config { .text = u8"보내기" }) };
        button->set_enabled(enabled);
        button->set_tooltip(std::u8string { reason });
        root->add(std::move(button));
        // live region인 판 안의 줄이 바뀌면 판이 알린다.
        auto board { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"board" }) };
        board->set_access_name(u8"상태");
        board->set_live_region(luil::access_live::polite);
        board->set_action(luil::ui_trigger::left_click, noop_action());
        board->add(make_note(u8"line", status));
        root->add(std::move(board));
        if (with_alert)
        {
            auto alert { make_note(u8"alert", u8"이름이 너무 깁니다") };
            alert->set_live_region(luil::access_live::assertive);
            root->add(std::move(alert));
        }
        return luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
    }
}

TEST_CASE("Snapshot diff reports enabled, help, and live region changes", "[ui][access]")
{
    const luil::access_snapshot before { luil::make_access_snapshot(make_live_tree(false, u8"받는 사람이 없습니다", u8"대기", false)) };
    REQUIRE(luil::diff_access_snapshots(before, luil::make_access_snapshot(make_live_tree(false, u8"받는 사람이 없습니다", u8"대기", false))).empty());

    // 단추가 살아나고 도움말이 바뀌면 그 단추의 property 하나다. 짝에 활성과 도움말이 실린다.
    const std::vector<luil::access_change> enabled { luil::diff_access_snapshots(before, luil::make_access_snapshot(make_live_tree(true, u8"", u8"대기", false))) };
    REQUIRE(enabled.size() == 1u);
    REQUIRE(enabled[0].kind == luil::access_change_kind::property);
    REQUIRE(enabled[0].previous.enabled == false);
    REQUIRE(enabled[0].current.enabled);
    REQUIRE(enabled[0].previous.help == u8"받는 사람이 없습니다");
    REQUIRE(enabled[0].current.help.empty());

    // live region 안의 줄이 바뀌면 줄의 property 뒤에 판의 live region 하나다.
    const std::vector<luil::access_change> status { luil::diff_access_snapshots(before, luil::make_access_snapshot(make_live_tree(false, u8"받는 사람이 없습니다", u8"보내는 중", false))) };
    REQUIRE(status.size() == 2u);
    REQUIRE(status[0].kind == luil::access_change_kind::property);
    REQUIRE(status[0].id.owner == u8"line");
    REQUIRE(status[1].kind == luil::access_change_kind::live_region);
    REQUIRE(status[1].id.owner == u8"board");

    // 글을 가진 채 새로 선 live region은 구조 변화 뒤에 스스로 알린다.
    const std::vector<luil::access_change> appeared { luil::diff_access_snapshots(before, luil::make_access_snapshot(make_live_tree(false, u8"받는 사람이 없습니다", u8"대기", true))) };
    REQUIRE(appeared.size() == 2u);
    REQUIRE(appeared[0].kind == luil::access_change_kind::structure);
    REQUIRE(appeared[1].kind == luil::access_change_kind::live_region);
    REQUIRE(appeared[1].id.owner == u8"alert");
}

TEST_CASE("A scroll area with a percent factory exposes its scroll position", "[ui][access]")
{
    std::optional<float> requested {};
    luil::scroll_area_config config {};
    config.owner = u8"log";
    config.content_height = 400.0f;
    config.scroll_offset = 150.0f;
    config.scroll = [](const float) { return luil::input_action {}; };
    config.scroll_to_percent = [&requested](const float percent) {
        requested = percent;
        return luil::input_action {};
    };
    luil::scroll_area_element area { std::move(config) };
    area.arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });

    // 창 100 / 내용 400이라 흘릴 범위는 300이고, 150은 그 절반이다.
    const luil::access_info info { area.accessibility() };
    REQUIRE(info.role == luil::access_role::pane);
    REQUIRE(info.scroll.has_value());
    REQUIRE(info.scroll->vertical_percent == 50.0f);
    REQUIRE(info.scroll->vertical_view_size == 25.0f);
    REQUIRE(info.scroll->horizontal_percent < 0.0f);

    // 100은 끝이다 — 픽셀로 바꾸지 않고 백분율 그대로 앱에 간다.
    luil::access_request end { luil::access_command::set_scroll_percent };
    end.vertical_percent = 100.0f;
    const auto planned { luil::plan_access_request(area, end) };
    REQUIRE(planned.has_value());
    REQUIRE(planned->size() == 1u);
    REQUIRE(requested == 100.0f);

    // 백분율 factory가 없는 영역은 지금처럼 구조로 접힌다.
    luil::scroll_area_config plain {};
    plain.content_height = 400.0f;
    plain.scroll = [](const float) { return luil::input_action {}; };
    luil::scroll_area_element folded { std::move(plain) };
    folded.arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
    REQUIRE(folded.accessibility().scroll.has_value() == false);
    REQUIRE(luil::plan_access_request(folded, end).has_value() == false);
}

TEST_CASE("Removing an unnamed subtree announces its surviving live region", "[ui][access][live]")
{
    const luil::ui_element_id board { kind_panel, u8"board" };
    const luil::ui_element_id list { kind_panel, u8"list" };
    const luil::ui_element_id line { kind_item, u8"line" };
    const luil::access_snapshot before {
        .entries = {
            { board, {}, { .role = luil::access_role::pane, .name = u8"상태", .live = luil::access_live::polite } },
            { list, board, { .role = luil::access_role::list } },
            { line, list, { .role = luil::access_role::static_text, .name = u8"기다리는 작업" } },
        },
    };
    const luil::access_snapshot after { { before.entries.front() } };

    const std::vector<luil::access_change> changes { luil::diff_access_snapshots(before, after) };
    REQUIRE(changes.size() == 2u);
    REQUIRE(changes[0].kind == luil::access_change_kind::structure);
    REQUIRE(changes[0].id == board);
    REQUIRE(changes[1].kind == luil::access_change_kind::live_region);
    REQUIRE(changes[1].id == board);
}

TEST_CASE("The announced focus follows the open menu highlight before the menu bar and the logical focus", "[ui][access][menu]")
{
    luil::menu_bar_config bar {};
    bar.owner = u8"main";
    bar.items = { { .key = u8"file", .label = u8"File" } };
    bar.state.current = u8"file";
    bar.set_state = [](const luil::menu_bar_state&) { return luil::input_action {}; };
    luil::menu_config menu {};
    menu.items = { { .key = u8"new", .label = u8"New" }, { .key = u8"open", .label = u8"Open" } };

    const luil::ui_element_id field { kind_item, u8"field" };
    const luil::ui_element_id opened { luil::ui_element_kind::menu_item, u8"open" };
    const luil::ui_element_id missing { luil::ui_element_kind::menu_item, u8"missing" };
    const luil::ui_element_id bar_item { luil::ui_element_kind::menu_bar_item, u8"file" };

    const auto make_tree = [&](const bool keyboard_bar) {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        luil::menu_bar_config current { bar };
        current.state.keyboard = keyboard_bar;
        root->add(std::make_unique<luil::menu_bar_element>(std::move(current)));
        root->add(std::make_unique<luil::menu_element>(menu));
        root->add(std::make_unique<luil::label_element>(field, luil::label_config { .text = u8"field" }));
        return luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
    };

    const luil::ui_tree raised { make_tree(true) };
    const luil::ui_tree resting { make_tree(false) };
    luil::interaction_snapshot interaction {};
    interaction.focused = field;

    REQUIRE(luil::access_announced_focus(resting, interaction) == field);
    REQUIRE(luil::access_announced_focus(raised, interaction) == bar_item);

    interaction.menu_highlight = opened;
    REQUIRE(luil::access_announced_focus(resting, interaction) == opened);
    REQUIRE(luil::access_announced_focus(raised, interaction) == opened);

    // 이 tree에 없는 강조는 알릴 자리가 아니다. 그 아래 순서로 물러선다.
    interaction.menu_highlight = missing;
    REQUIRE(luil::access_announced_focus(resting, interaction) == field);
    REQUIRE(luil::access_announced_focus(raised, interaction) == bar_item);

    interaction.focused = {};
    REQUIRE(luil::access_announced_focus(resting, interaction) == luil::ui_element_id {});
}

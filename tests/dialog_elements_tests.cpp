#include "desktop_controls.h"

#include "luil/ui/dialog_elements.h"

#include "luil/generated/codicons.h"
#include "luil/ui/ui_element.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <limits>
#include <utility>
#include <vector>

// dialog 캡션은 "없는 것은 두지 않는다"는 규약으로 조립된다.
// 비어 있는 설정 항목이 그 부분을 아예 만들지 않는지, 그리고 잡아 끈 양이
// 논리 픽셀로 나오는지를 못박는다.

TEST_CASE("A dialog caption omits the parts that were not configured", "[ui][dialog]")
{
    luil::dialog_caption_config config {};
    config.title = u8"제목";
    // 정적 사이저는 논리 픽셀이다 (다른 element의 height_for와 같은 단위).
    REQUIRE(luil::dialog_caption_element::height_for(config) == 34.0f);
    luil::dialog_caption_element caption { std::move(config) };
    caption.arrange({ { 0.0f, 0.0f, 200.0f, 0.0f }, 1.0f });

    // 높이는 설정이 정하고 slot의 높이는 무시한다.
    REQUIRE(caption.bounds().height == 34.0f);
    // 닫기 액션이 없으면 버튼도 없고, 이동 factory가 없으면 잡아도 움직이지 않는다.
    REQUIRE(caption.children().empty());
    REQUIRE(caption.pointer_drag() == nullptr);
}

TEST_CASE("A dialog caption puts the close button above its own drag area", "[ui][dialog]")
{
    bool closed { false };
    luil::dialog_caption_config config {};
    config.close = [&closed](const luil::ui_action_context&) -> std::vector<luil::input_action> {
        closed = true;
        return {};
    };
    config.move = [](const float, const float) { return luil::input_action {}; };
    luil::dialog_caption_element caption { std::move(config) };
    caption.arrange({ { 0.0f, 0.0f, 200.0f, 0.0f }, 1.0f });

    REQUIRE(caption.children().size() == 1u);
    const luil::ui_element* const button { caption.hit_test(180.0f, 17.0f) };
    REQUIRE(button != nullptr);
    REQUIRE(button->id().kind == luil::ui_element_kind::dialog_caption_close);

    const luil::ui_action* const action { button->action(luil::ui_trigger::left_click) };
    REQUIRE(action != nullptr);
    static_cast<void>((*action)(luil::ui_action_context { button->id(), 180.0f, 17.0f, false }));
    REQUIRE(closed);

    // 버튼 밖의 캡션은 캡션 자신이 받는다.
    //  - 이 자리가 잡아 끄는 손잡이다.
    const luil::ui_element* const bar { caption.hit_test(20.0f, 17.0f) };
    REQUIRE(bar != nullptr);
    REQUIRE(bar->id().kind == luil::ui_element_kind::dialog_caption);
}

TEST_CASE("A dialog caption reports drag deltas in logical pixels", "[ui][dialog]")
{
    float moved_x { 0.0f };
    float moved_y { 0.0f };
    luil::dialog_caption_config config {};
    config.move = [&moved_x, &moved_y](const float dx, const float dy) {
        moved_x = dx;
        moved_y = dy;
        return luil::input_action {};
    };
    luil::dialog_caption_element caption { std::move(config) };
    caption.arrange({ { 0.0f, 0.0f, 200.0f, 0.0f }, 2.0f });
    REQUIRE(caption.bounds().height == 68.0f);

    const luil::pointer_drag_target* const target { caption.pointer_drag() };
    REQUIRE(target != nullptr);
    const luil::ui_action_context previous { caption.id(), 10.0f, 10.0f, false };
    const luil::ui_action_context current { caption.id(), 30.0f, 40.0f, false };

    // 배율 2에서 물리 20·30px 이동은 논리 10·15px이다.
    const std::vector<luil::input_action> actions { target->on_move(previous, current) };
    REQUIRE(actions.size() == 1u);
    REQUIRE(moved_x == 10.0f);
    REQUIRE(moved_y == 15.0f);

    // 좌표가 그대로면 메시지를 내지 않는다.
    REQUIRE(target->on_move(current, current).empty());
}

TEST_CASE("A dialog caption asks for the grab cursor only when it can move", "[ui][dialog][cursor]")
{
    const luil::interaction_snapshot idle {};

    luil::dialog_caption_config fixed {};
    fixed.title = u8"제목";
    const luil::dialog_caption_element still { std::move(fixed) };
    REQUIRE(still.cursor_at(10.0f, 10.0f, idle) == luil::ui_cursor::inherit);

    luil::dialog_caption_config movable {};
    movable.move = [](const float, const float) { return luil::input_action {}; };
    luil::dialog_caption_element caption { std::move(movable) };
    caption.arrange({ { 0.0f, 0.0f, 200.0f, 0.0f }, 1.0f });
    REQUIRE(caption.cursor_at(10.0f, 10.0f, idle) == luil::ui_cursor::grab);

    // 눌린 채 끄는 동안에는 잡은 모양이다.
    luil::interaction_snapshot holding {};
    holding.pressed = caption.id();
    REQUIRE(caption.cursor_at(10.0f, 10.0f, holding) == luil::ui_cursor::grabbing);
}

TEST_CASE("A text input measures IME span queries against the queried document", "[ui][dialog][ime]")
{
    constexpr luil::ui_element_kind kind_query { luil::application_element_kind(0) };
    // element는 확정 글이 비어 있다 — 조합이 막 시작된 상태다.
    // byte 하나가 10px인 가짜 측정기다. 배치에도 넣어야 shaping 구성이 native 배치 대신 이 측정기를 쓴다.
    const luil::text_measurer measure { [](const std::u8string_view text, float) { return static_cast<float>(text.size()) * 10.0f; } };
    luil::text_input_element input { { kind_query, u8"query" }, luil::text_input_view {}, luil::text_input_config {} };
    input.arrange({ .slot = { 100.0f, 10.0f, 214.0f, 20.0f }, .scale = 1.0f, .measurer = &measure });

    // 조합 문서 "abcdef"의 [2, 4) 구간 — 확정 글(0바이트)이 아니라
    // 질의한 문서로 재야 한다. 왼쪽 여백 7px + 2글자 = x 127.
    const auto span { input.text_span_bounds({ u8"abcdef", 6u, 2u, 4u }, measure) };
    REQUIRE(span.has_value());
    REQUIRE(span->x == 127.0f);
    REQUIRE(span->width == 20.0f);
    REQUIRE(span->y == 10.0f);
    REQUIRE(span->height == 20.0f);

    // 문서 밖 offset은 끝으로 잘린다.
    const auto clamped { input.text_span_bounds({ u8"ab", 2u, 10u, 20u }, measure) };
    REQUIRE(clamped.has_value());
    REQUIRE(clamped->x == 127.0f);
    REQUIRE(clamped->width == 0.0f);

    // 글이 칸보다 길면 caret이 보이도록 민 가로 스크롤이 반영된다.
    // 안쪽 폭 200px, 글 30바이트 = 300px, caret 끝 → 스크롤 100px.
    const auto scrolled { input.text_span_bounds({ u8"012345678901234567890123456789", 30u, 30u, 30u }, measure) };
    REQUIRE(scrolled.has_value());
    REQUIRE(scrolled->x == 100.0f + 7.0f - 100.0f + 300.0f);
}

TEST_CASE("A text input announces the caret flip only while focused", "[ui][dialog][update]")
{
    constexpr luil::ui_element_kind kind_query { luil::application_element_kind(0) };
    const luil::text_input_element input { { kind_query, u8"query" }, luil::text_input_view {}, luil::text_input_config {} };

    // 초점이 없으면 caret도 없어 예고할 것이 없다.
    const std::chrono::steady_clock::time_point focused_at { std::chrono::seconds { 100 } };
    const luil::update_context context { focused_at + luil::caret_blink_interval / 4 };
    REQUIRE(input.next_update(context, {}).has_value() == false);

    // 초점을 받은 동안은 다음 반주기 경계를 예고한다 (위상은 초점 시각 기준).
    luil::interaction_snapshot focused {};
    focused.focused_input = input.id();
    focused.focus_started_at = focused_at;
    REQUIRE(input.next_update(context, focused) == focused_at + luil::caret_blink_interval);

    // 다른 박스의 초점은 내 caret이 아니다.
    focused.focused_input = { kind_query, u8"other" };
    REQUIRE(input.next_update(context, focused).has_value() == false);
}

TEST_CASE("A text input reserves room for the glyph and the clear button", "[ui][dialog]")
{
    // 담는 쪽이 칸 폭을 정하므로(측정 단계가 없다) 아이콘이 먹는 폭을 알려 준다.
    REQUIRE(luil::text_input_element::leading_width_for(luil::text_input_config {}) == 0.0f);
    REQUIRE(luil::text_input_element::trailing_width_for(luil::text_input_config {}, luil_test::desktop_metrics()) == 0.0f);

    luil::text_input_config searchable {};
    searchable.leading_glyph = luil::codicons::icon_search;
    searchable.clear = [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; };
    REQUIRE(luil::text_input_element::leading_width_for(searchable) == luil::text_input_glyph_size + luil::text_input_icon_gap);
    REQUIRE(luil::text_input_element::trailing_width_for(searchable, luil_test::desktop_metrics()) == luil::text_input_clear_size + luil::text_input_icon_gap);
}

TEST_CASE("A text input's own font size drives the hit offsets, the unit text and the note line", "[ui][text-input]")
{
    // 글자마다 크기의 절반을 먹는 측정기다.
    const luil::text_measurer half_width { [](const std::u8string_view text, const float pixel_size) { return static_cast<float>(text.size()) * pixel_size * 0.5f; } };
    const luil::measure_context measure { .scale = 1.0f, .measurer = &half_width };
    const auto offset_in = [&](const luil::text_input_config& config, const float scale) {
        luil::text_input_view value {};
        value.text = u8"abcdefgh";
        luil::text_input_element input { { luil::application_element_kind(50), u8"sized" }, value, config };
        input.arrange({ .slot = { 0.0f, 0.0f, 200.0f * scale, 28.0f * scale }, .scale = scale, .measurer = &half_width });
        // 글은 여백 7 뒤에서 시작한다. 그 뒤 33 논리 픽셀은 11에서 여섯 글자, 22에서 세 글자다.
        return input.offset_at(40.0f * scale, half_width);
    };
    luil::text_input_config config {};
    config.trailing_text = u8"MB";
    config.error = u8"error";

    REQUIRE(offset_in(config, 1.0f) == 6u);
    REQUIRE(luil::text_input_element::trailing_width_for(config, measure) == 11.0f + luil::text_input_icon_gap);
    REQUIRE(luil::text_input_element::error_height_for(config) == luil::text_input_error_height);

    config.font_size = 22.0f;
    REQUIRE(offset_in(config, 1.0f) == 3u);
    REQUIRE(offset_in(config, 2.0f) == 3u);
    REQUIRE(luil::text_input_element::trailing_width_for(config, measure) == 22.0f + luil::text_input_icon_gap);
    REQUIRE(luil::text_input_element::error_height_for(config) == luil::text_input_error_height * 2.0f);
    config.error.clear();
    REQUIRE(luil::text_input_element::error_height_for(config) == 0.0f);
    config.warning_text = u8"warning";
    REQUIRE(luil::text_input_element::error_height_for(config) == luil::text_input_error_height * 2.0f);

    // 쓸 수 없는 값은 기본이다.
    for (const float broken : { 0.0f, -3.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
    {
        config.font_size = broken;
        REQUIRE(offset_in(config, 1.0f) == 6u);
        REQUIRE(luil::text_input_element::error_height_for(config) == luil::text_input_error_height);
    }
}

TEST_CASE("A text input makes the clear button only when the app gives an action", "[ui][dialog]")
{
    constexpr luil::ui_element_kind kind_query { luil::application_element_kind(0) };

    // 없는 것은 두지 않는다 — 액션이 없으면 버튼도 없다.
    const luil::text_input_element plain { { kind_query, u8"query" }, luil::text_input_view {}, luil::text_input_config {} };
    REQUIRE(plain.children().empty());

    luil::text_input_config config {};
    config.clear = [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; };
    const luil::text_input_element clearable { { kind_query, u8"query" }, luil::text_input_view {}, std::move(config) };
    REQUIRE(clearable.children().size() == 1u);
    const luil::ui_element& button { *clearable.children()[0] };
    // 칸의 owner를 그대로 물려받아 칸이 여럿이어도 갈린다.
    REQUIRE(button.id() == luil::ui_element_id { luil::ui_element_kind::text_input_clear, u8"query" });
    // 칸 안의 보조 버튼이다. Tab의 자리는 칸이지 이 버튼이 아니다.
    REQUIRE(button.tab_stop() == false);
}

TEST_CASE("A leading glyph moves where the pointer lands in the text", "[ui][dialog]")
{
    // 그리기·offset_at·IME 질의가 같은 inner_width를 쓰는지를 hit test 쪽에서 본다.
    // byte 하나가 10px인 가짜 측정기다. 배치에도 넣어 shaping 구성에서도 이 측정기로 잰다.
    constexpr luil::ui_element_kind kind_query { luil::application_element_kind(0) };
    const luil::text_measurer measure { [](const std::u8string_view text, float) { return static_cast<float>(text.size()) * 10.0f; } };
    luil::text_input_view value {};
    value.text = u8"abcdef";

    luil::text_input_element plain { { kind_query, u8"query" }, value, luil::text_input_config {} };
    plain.arrange({ .slot = { 100.0f, 10.0f, 214.0f, 20.0f }, .scale = 1.0f, .measurer = &measure });
    // 글 시작은 x + 7이고 거기서 25px 오른쪽은 두 경계 사이의 한가운데다.
    REQUIRE(plain.offset_at(100.0f + 7.0f + 25.0f, measure) == 3u);

    luil::text_input_config searchable {};
    searchable.leading_glyph = luil::codicons::icon_search;
    luil::text_input_element searched { { kind_query, u8"query" }, std::move(value), std::move(searchable) };
    searched.arrange({ .slot = { 100.0f, 10.0f, 214.0f, 20.0f }, .scale = 1.0f, .measurer = &measure });
    // 글이 글리프 칸(14 + 5)만큼 오른쪽으로 밀렸으므로 같은 좌표가 앞쪽 글자를 가리킨다.
    REQUIRE(searched.offset_at(100.0f + 7.0f + 25.0f, measure) == 1u);
}

TEST_CASE("A composing text input places the pointer on the displayed text", "[ui][dialog]")
{
    // 누름은 host가 조합을 확정한 뒤에 온다. 확정된 글이 곧 표시 문서라 포인터는 표시 문서에서 잰다.
    const luil::text_measurer measure { [](const std::u8string_view text, float) { return static_cast<float>(text.size()) * 10.0f; } };
    luil::text_input_view value {};
    value.text = u8"ab";
    value.caret = 2;
    value.anchor = 2;
    value.composing = true;
    value.composition_text = u8"abcdef";
    value.composition_caret = 6;
    value.composing_begin = 2;
    value.composing_end = 6;
    luil::text_input_element input { { luil::application_element_kind(0), u8"query" }, value, luil::text_input_config {} };
    input.arrange({ .slot = { 100.0f, 10.0f, 214.0f, 20.0f }, .scale = 1.0f, .measurer = &measure });
    // 조합 글 안쪽(넷째 경계)이다. 확정 글로 재면 그 끝(2)으로 뭉개진다.
    REQUIRE(input.offset_at(100.0f + 7.0f + 42.0f, measure) == 4u);
    REQUIRE(input.offset_at(100.0f + 7.0f + 500.0f, measure) == 6u);
    REQUIRE(input.offset_at(100.0f + 7.0f + 12.0f, measure) == 1u);
}

TEST_CASE("Long UTF-8 input hit testing measures logarithmically many prefixes", "[ui][dialog]")
{
    luil::text_input_view value {};
    for (int index = 0; index < 4096; ++index)
        value.text += u8"가";
    std::size_t calls {};
    const luil::text_measurer measure { [&](const std::u8string_view text, float) {
        ++calls;
        return static_cast<float>(text.size());
    }
    };
    luil::text_input_element input { { luil::application_element_kind(0), u8"long" }, value, {} };
    input.arrange({ .slot = { 0.0f, 0.0f, 20000.0f, 24.0f }, .scale = 1.0f, .measurer = &measure });
    REQUIRE(input.offset_at(7.0f + 6001.0f, measure) == 6000u);
    REQUIRE(calls < 32u);
}

TEST_CASE("Text hit testing keeps zero-width marks with the chosen boundary", "[ui][dialog]")
{
    luil::text_input_view value {};
    value.text = u8"ab~c";
    const luil::text_measurer measure { [](const std::u8string_view text, float) { return static_cast<float>(text.size() - (text.find(u8'~') != std::u8string_view::npos ? 1 : 0)); } };
    luil::text_input_element input { { luil::application_element_kind(0), u8"marks" }, value, {} };
    input.arrange({ .slot = { 0.0f, 0.0f, 200.0f, 24.0f }, .scale = 1.0f, .measurer = &measure });
    REQUIRE(input.offset_at(7.0f + 1.6f, measure) == 3u);
}

TEST_CASE("A password box draws a dot per character and maps positions back to the text", "[ui][dialog][secret]")
{
    // byte 하나가 10px인 가짜 측정기다. 점(U+25CF)은 3바이트라 30px이다.
    const luil::text_measurer measure { [](const std::u8string_view text, float) { return static_cast<float>(text.size()) * 10.0f; } };
    luil::text_input_view value {};
    value.text = u8"a한b";
    luil::text_input_config config {};
    config.secret = true;
    luil::text_input_element input { { luil::application_element_kind(0), u8"password" }, value, config };
    input.arrange({ .slot = { 100.0f, 10.0f, 214.0f, 20.0f }, .scale = 1.0f, .measurer = &measure });

    // 점 경계는 0, 30, 60, 90px이다. 35px은 첫 점 뒤이고 원래 글에서는 'a' 뒤(1)다.
    REQUIRE(input.offset_at(100.0f + 7.0f + 35.0f, measure) == 1u);
    // 50px은 둘째 점 뒤이고 원래 글에서는 '한' 뒤(4)다 — 한글의 바이트 폭과 상관없다.
    REQUIRE(input.offset_at(100.0f + 7.0f + 50.0f, measure) == 4u);
    REQUIRE(input.offset_at(100.0f + 7.0f + 200.0f, measure) == 5u);

    // IME 질의도 점으로 잰다. 원래 글의 [1, 4)는 둘째 점 하나다.
    const auto span { input.text_span_bounds({ value.text, 5u, 1u, 4u }, measure) };
    REQUIRE(span.has_value());
    REQUIRE(span->x == 100.0f + 7.0f + 30.0f);
    REQUIRE(span->width == 30.0f);

    // 보조 기술은 점을 받고, 플랫폼은 진짜 글과 암호 칸 표식을 받는다.
    REQUIRE(input.accessibility().value == u8"●●●");
    REQUIRE(input.accessibility().secret);
    const auto snapshot { input.text_input() };
    REQUIRE(snapshot.has_value());
    REQUIRE(snapshot->text == u8"a한b");
    REQUIRE(snapshot->secret);
}

TEST_CASE("Revealing a password box shows the text but keeps it a password box", "[ui][dialog][secret]")
{
    const luil::text_measurer measure { [](const std::u8string_view text, float) { return static_cast<float>(text.size()) * 10.0f; } };
    luil::text_input_view value {};
    value.text = u8"a한b";
    luil::text_input_config config {};
    config.secret = true;
    config.reveal = true;
    luil::text_input_element input { { luil::application_element_kind(0), u8"password" }, value, config };
    input.arrange({ .slot = { 100.0f, 10.0f, 214.0f, 20.0f }, .scale = 1.0f, .measurer = &measure });

    // 그대로 그리므로 원래 글의 경계로 잰다 (0, 10, 40, 50px).
    REQUIRE(input.offset_at(100.0f + 7.0f + 35.0f, measure) == 4u);
    REQUIRE(input.accessibility().value == u8"a한b");
    // 복사 막기·키보드 종류는 그대로다.
    REQUIRE(input.accessibility().secret);
    REQUIRE(input.text_input()->secret);
}

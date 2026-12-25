#include "luil/ui/text_layout.h"

#include "host/font_registry.h"
#include "luil/text/grapheme.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/markdown_element.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/ui_tree.h"
#include "raster_probe.h"
#include "ui/text_layout_internal.h"
#include "ui/text_layout_skia.h"
#include "ui/visible_text_ranges.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkTypeface.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

TEST_CASE("Native layout drawing and measurement share glyph runs and caret geometry", "[ui][text-layout][native]")
{
    const auto face { luil::configured_ui_typeface() };
    REQUIRE(face != nullptr);
    const SkFont font { face, 24.0f };
    const luil::text_layout_request request { .text = u8"office e\u0301 각 🇰🇷 👩🏽‍💻", .font_size = 24.0f };
    const auto layout { luil::make_font_text_layout(request, font) };
    REQUIRE(layout.backend() != luil::text_layout_backend::unavailable);
    REQUIRE_FALSE(layout.runs().empty());
    if (luil::ui_text_shaping_enabled())
    {
        // cache를 비워 같은 값을 꺼내 비교하지 않고 측정 경로가 따로 지은 값과 견준다.
        luil::clear_text_layout_cache();
        REQUIRE(luil::measure_text(request.text, font) == Catch::Approx(layout.size().width));
    }
    for (const auto at : luil::text::grapheme_boundaries(request.text))
    {
        const auto caret { layout.caret_rect(at) };
        REQUIRE(layout.hit_test({ caret.x, 1.0f }).offset == at);
    }
    SkBitmap bitmap {};
    bitmap.allocN32Pixels(900, 80);
    bitmap.eraseColor(SK_ColorWHITE);
    SkCanvas canvas { bitmap };
    luil::draw_text_layout(canvas, layout, { 5.0f, 5.0f }, luil::solid_paint(SK_ColorBLACK));
    bool ink { false };
    for (int y { 0 }; y < bitmap.height(); ++y)
        for (int x { 0 }; x < bitmap.width(); ++x)
            ink = ink || bitmap.getColor(x, y) != SK_ColorWHITE;
    REQUIRE(ink);
}

TEST_CASE("Native layout cache reuses immutable results and respects revisions and its byte budget", "[ui][text-layout][cache]")
{
    luil::clear_text_layout_cache();
    const luil::text_layout_request request { .text = u8"ffi cache", .font_size = 18.0f };
    const auto first { luil::make_text_layout(request) };
    const auto second { luil::make_text_layout(request) };
    REQUIRE(first.caret_stops().data() == second.caret_stops().data());
    REQUIRE(luil::text_layout_cache_usage().hits > 0);
    luil::invalidate_text_layouts();
    const auto changed { luil::make_text_layout(request) };
    REQUIRE(first.caret_stops().data() != changed.caret_stops().data());
    auto bold { request };
    bold.styles.push_back({ 0, 3, true });
    const auto styled { luil::make_text_layout(bold) };
    REQUIRE(styled.caret_stops().data() != changed.caret_stops().data());
    for (int index { 0 }; index < 550; ++index)
    {
        const auto number { std::to_string(index) };
        std::u8string text { u8"entry " };
        text.append(reinterpret_cast<const char8_t*>(number.data()), number.size());
        static_cast<void>(luil::make_text_layout({ .text = std::move(text), .font_size = 18.0f }));
    }
    const auto usage { luil::text_layout_cache_usage() };
    REQUIRE(usage.entries <= 512);
    REQUIRE(usage.bytes <= 16 * 1024 * 1024);
    REQUIRE(first.text() == request.text);

    // 항목 수 상한보다 훨씬 적은 수의 큰 항목으로 byte 예산을 넘긴다.
    constexpr std::size_t limit { 16 * 1024 * 1024 };
    luil::clear_text_layout_cache();
    const std::u8string bulk(40000, u8'x');
    const auto each { luil::make_text_layout({ .text = bulk, .font_size = 18.0f }).storage_bytes() };
    REQUIRE(each > 0);
    REQUIRE(each < limit / 2);
    const std::size_t count { limit / each + 2 };
    REQUIRE(count < 512);
    for (std::size_t index { 0 }; index < count; ++index)
    {
        const auto number { std::to_string(index) };
        std::u8string text { bulk };
        text.append(reinterpret_cast<const char8_t*>(number.data()), number.size());
        static_cast<void>(luil::make_text_layout({ .text = std::move(text), .font_size = 18.0f }));
    }
    const auto budget { luil::text_layout_cache_usage() };
    REQUIRE(budget.bytes <= limit);
    REQUIRE(budget.bytes > limit / 2);
    REQUIRE(budget.entries < count);
}

TEST_CASE("Native layout cache keys normalize geometry-free fields", "[ui][text-layout][cache]")
{
    const auto face { luil::configured_ui_typeface() };
    REQUIRE(face != nullptr);
    const SkFont font { face, 18.0f };
    luil::clear_text_layout_cache();
    // NaN 폭은 접지 않는 요청과 같다. key에 NaN이 남으면 같은 요청이 영영 맞지 않는다.
    const luil::text_layout_request unmeasured { .text = u8"normalized key", .width = std::numeric_limits<float>::quiet_NaN(), .wrap = true, .line_height = std::numeric_limits<float>::quiet_NaN() };
    const auto first { luil::make_font_text_layout(unmeasured, font) };
    const auto second { luil::make_font_text_layout(unmeasured, font) };
    REQUIRE(first.caret_stops().data() == second.caret_stops().data());
    // 접지 않으면 폭은 기하에 쓰이지 않고, face는 글꼴이 이미 정했다.
    const auto narrow { luil::make_font_text_layout({ .text = u8"unwrapped", .width = 10.0f }, font) };
    const auto wide { luil::make_font_text_layout({ .text = u8"unwrapped", .face = luil::text_layout_face::code, .width = 500.0f }, font) };
    REQUIRE(narrow.caret_stops().data() == wide.caret_stops().data());
    const auto usage { luil::text_layout_cache_usage() };
    REQUIRE(usage.entries == 2);
    REQUIRE(usage.hits == 2);
    REQUIRE(usage.misses == 2);
}

TEST_CASE("Native layout cache evicts the least recently used entry", "[ui][text-layout][cache]")
{
    luil::clear_text_layout_cache();
    const auto numbered = [](const int index) {
        const auto number { std::to_string(index) };
        std::u8string text { u8"lru " };
        text.append(reinterpret_cast<const char8_t*>(number.data()), number.size());
        return luil::text_layout_request { .text = std::move(text), .font_size = 18.0f };
    };
    const luil::text_layout_request recent { .text = u8"lru recent", .font_size = 18.0f };
    const luil::text_layout_request oldest { .text = u8"lru oldest", .font_size = 18.0f };
    static_cast<void>(luil::make_text_layout(recent));
    static_cast<void>(luil::make_text_layout(oldest));
    for (int index { 0 }; index < 510; ++index)
        static_cast<void>(luil::make_text_layout(numbered(index)));
    REQUIRE(luil::text_layout_cache_usage().entries == 512);
    // 먼저 넣었어도 다시 쓴 항목은 앞으로 온다. 다음 항목이 밀어내는 것은 그 뒤에 남은 oldest다.
    static_cast<void>(luil::make_text_layout(recent));
    static_cast<void>(luil::make_text_layout(numbered(510)));
    REQUIRE(luil::text_layout_cache_usage().entries == 512);
    const auto before { luil::text_layout_cache_usage() };
    static_cast<void>(luil::make_text_layout(recent));
    REQUIRE(luil::text_layout_cache_usage().hits == before.hits + 1);
    static_cast<void>(luil::make_text_layout(oldest));
    REQUIRE(luil::text_layout_cache_usage().misses == before.misses + 1);
}

TEST_CASE("Native layout cache compares the whole key when hashes collide", "[ui][text-layout][cache]")
{
    // 시험이 실패해도 다음 시험에 같은 hash가 남지 않게 되돌린다.
    struct forced_hash
    {
        forced_hash() { luil::set_text_layout_cache_hash_for_test(7); }
        ~forced_hash() { luil::set_text_layout_cache_hash_for_test(std::nullopt); }
    };
    const forced_hash scope {};
    const luil::text_layout_request left { .text = u8"collide left", .font_size = 18.0f };
    const luil::text_layout_request right { .text = u8"collide right", .font_size = 18.0f };
    const auto first { luil::make_text_layout(left) };
    const auto second { luil::make_text_layout(right) };
    REQUIRE(first.text() == left.text);
    REQUIRE(second.text() == right.text);
    REQUIRE(first.caret_stops().data() != second.caret_stops().data());
    REQUIRE(luil::text_layout_cache_usage().entries == 2);
    // 같은 bucket에서도 원문이 같은 항목만 맞는다.
    const auto again_left { luil::make_text_layout(left) };
    const auto again_right { luil::make_text_layout(right) };
    REQUIRE(again_left.caret_stops().data() == first.caret_stops().data());
    REQUIRE(again_right.caret_stops().data() == second.caret_stops().data());
    // 원문이 같고 크기만 다른 요청도 같은 bucket에서 갈라진다.
    auto larger { left };
    larger.font_size = 24.0f;
    const auto large { luil::make_text_layout(larger) };
    REQUIRE(large.caret_stops().data() != first.caret_stops().data());
    auto usage { luil::text_layout_cache_usage() };
    REQUIRE(usage.entries == 3);
    REQUIRE(usage.hits == 2);
    REQUIRE(usage.misses == 3);
    // 지난 revision을 거둘 때 같은 bucket의 색인도 함께 지워야 다시 지은 값이 낡은 항목에 맞지 않는다.
    luil::invalidate_text_layouts();
    const auto rebuilt { luil::make_text_layout(left) };
    REQUIRE(rebuilt.caret_stops().data() != first.caret_stops().data());
    REQUIRE(luil::make_text_layout(left).caret_stops().data() == rebuilt.caret_stops().data());
    usage = luil::text_layout_cache_usage();
    REQUIRE(usage.entries == 1);
}

TEST_CASE("Native layout cache drops stale revisions and keeps one entry per request", "[ui][text-layout][cache]")
{
    luil::clear_text_layout_cache();
    const luil::text_layout_request request { .text = u8"stale revision", .font_size = 18.0f };
    static_cast<void>(luil::make_text_layout(request));
    luil::invalidate_text_layouts();
    static_cast<void>(luil::make_text_layout(request));
    REQUIRE(luil::text_layout_cache_usage().entries == 1);

    luil::clear_text_layout_cache();
    const luil::text_layout_request shared { .text = u8"concurrent miss", .font_size = 18.0f };
    std::vector<luil::text_layout> results(4);
    std::vector<std::thread> workers {};
    for (std::size_t index { 0 }; index < results.size(); ++index)
        workers.emplace_back([&results, &shared, index] { results[index] = luil::make_text_layout(shared); });
    for (auto& worker : workers)
        worker.join();
    REQUIRE(luil::text_layout_cache_usage().entries == 1);
    for (const auto& result : results)
        REQUIRE(result.caret_stops().data() == results.front().caret_stops().data());
}

TEST_CASE("Native layout reports an empty typeface as unavailable", "[ui][text-layout][native]")
{
    // SkFont는 nullptr typeface를 빈 typeface로 바꾼다. 폭이 모두 0이니 호출자가 자기 측정기로 돌아가야 한다.
    const auto layout { luil::make_font_text_layout({ .text = u8"abc" }, SkFont { sk_sp<SkTypeface> {}, 12.0f }) };
    REQUIRE(layout.backend() == luil::text_layout_backend::unavailable);
}

TEST_CASE("Relayout honors the requested font size", "[ui][text-layout][native]")
{
    const auto face { luil::configured_ui_typeface() };
    REQUIRE(face != nullptr);
    const std::u8string text { u8"remake size" };
    const auto small { luil::make_font_text_layout({ .text = text, .font_size = 12.0f }, SkFont { face, 12.0f }) };
    const auto large { luil::remake_text_layout(small, { .text = text, .font_size = 24.0f }) };
    const auto direct { luil::make_font_text_layout({ .text = text, .font_size = 24.0f }, SkFont { face, 24.0f }) };
    REQUIRE(large.size().width == Catch::Approx(direct.size().width));
    REQUIRE(large.size().width > small.size().width * 1.5f);
}

TEST_CASE("Invalid UTF-8 measures like its layout without changing byte offsets", "[ui][text-layout][native]")
{
    const auto face { luil::configured_ui_typeface() };
    REQUIRE(face != nullptr);
    const SkFont font { face, 24.0f };
    std::u8string text { u8"AVA" };
    text.push_back(static_cast<char8_t>(0xFF));
    text.append(u8"To office");
    const auto layout { luil::make_font_text_layout({ .text = text, .font_size = 24.0f }, font) };
    // 고친 사본으로 shape하면 U+FFFD가 3 byte라 원문 offset이 어긋난다. 원문 그대로 끈 구성으로 잰다.
    REQUIRE(layout.backend() == luil::text_layout_backend::primitive);
    REQUIRE(layout.text() == text);
    REQUIRE(layout.lines().back().end == text.size());
    if (luil::ui_text_shaping_enabled())
    {
        luil::clear_text_layout_cache();
        REQUIRE(luil::measure_text(text, font) == Catch::Approx(layout.size().width));
    }
}

TEST_CASE("Input and document queries agree with the arranged native text layout", "[ui][text-layout][native]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("The configured application retains the legacy text input path");
    const std::u8string text { u8"office e\u0301" };
    luil::text_input_view view { .text = text };
    luil::text_input_element input { { luil::application_element_kind(1) }, view, {} };
    input.arrange({ { 0.0f, 0.0f, 500.0f, 30.0f } });
    for (const auto at : luil::text::grapheme_boundaries(text))
    {
        const auto bounds { input.text_span_bounds({ text, 0, at, at }, luil::default_text_measurer()) };
        REQUIRE(bounds.has_value());
        REQUIRE(input.offset_at(bounds->x, luil::default_text_measurer()) == at);
    }
    luil::text_area_config config {};
    config.wrap = false;
    config.font_size = 20.0f;
    config.spans = std::make_shared<const std::vector<luil::text_span>>(std::vector<luil::text_span> { { 0, 6, luil::text_color_role::accent, true } });
    config.wrap_cache = std::make_shared<luil::text_area_wrap_cache>();
    luil::text_area_element document { { luil::application_element_kind(2) }, view, config };
    document.arrange({ { 0.0f, 0.0f, 500.0f, 100.0f } });
    const auto layout { luil::make_text_layout({ .text = text, .font_size = 20.0f, .styles = { { 0, 6, true } } }) };
    const auto start { document.text_span_bounds({ text, 0, 0, 0 }, luil::default_text_measurer()) };
    const auto end { document.text_span_bounds({ text, 0, text.size(), text.size() }, luil::default_text_measurer()) };
    REQUIRE(end->x - start->x == Catch::Approx(layout.size().width));
    const auto misses { luil::text_layout_cache_usage().misses };
    luil::text_area_element unchanged { { luil::application_element_kind(2) }, view, config };
    unchanged.arrange({ { 0.0f, 0.0f, 500.0f, 100.0f } });
    REQUIRE(luil::text_layout_cache_usage().misses == misses);
    const auto original_face { luil::configured_ui_typeface() };
    struct restore_fonts
    {
        std::u8string ui {};
        std::u8string code {};
        ~restore_fonts() { luil::set_configured_fonts(ui, code); }
    } restore { luil::configured_ui_family(), luil::configured_code_family() };
    luil::set_configured_fonts(u8"Courier New", {});
    const std::u8string alternate { u8"wide WW illi" };
    const auto bounds { input.text_span_bounds({ alternate, 0, 0, alternate.size() }, luil::default_text_measurer()) };
    const auto original { luil::make_font_text_layout({ .text = alternate }, SkFont { original_face, 11.0f }) };
    REQUIRE(bounds->width == Catch::Approx(original.size().width));

}

TEST_CASE("An italic span lays out as an italic style request and only the paragraph whose italic changed is shaped again", "[ui][text-layout][native][syntax]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("The configured application retains the legacy text input path");

    // 기울임 구간의 배치 폭이 `styles { italic }` 요청의 폭과 같다. 굵기 구간과 같은 길이다.
    const std::u8string text { u8"office text" };
    luil::text_input_view view { .text = text };
    luil::text_area_config config {};
    config.wrap = false;
    config.font_size = 20.0f;
    config.spans = std::make_shared<const std::vector<luil::text_span>>(std::vector<luil::text_span> { { 0, 6, luil::text_color_role::comment, false, luil::text_background_role::none, true } });
    luil::text_area_element document { { luil::application_element_kind(2) }, view, config };
    document.arrange({ { 0.0f, 0.0f, 500.0f, 100.0f } });
    const auto italic { luil::make_text_layout({ .text = text, .font_size = 20.0f, .styles = { { 0, 6, false, true } } }) };
    const auto upright { luil::make_text_layout({ .text = text, .font_size = 20.0f }) };
    const auto start { document.text_span_bounds({ text, 0, 0, 0 }, luil::default_text_measurer()) };
    const auto end { document.text_span_bounds({ text, 0, text.size(), text.size() }, luil::default_text_measurer()) };
    REQUIRE(start.has_value());
    REQUIRE(end.has_value());
    REQUIRE(end->x - start->x == Catch::Approx(italic.size().width));
    // 기울임과 굵기는 따로 쥔다. 굵은 구간의 폭이 기울임 구간의 폭을 대신하지 않는다.
    const auto bold { luil::make_text_layout({ .text = text, .font_size = 20.0f, .styles = { { 0, 6, true, false } } }) };
    REQUIRE(italic.size().width > 0.0f);
    REQUIRE(upright.size().width > 0.0f);
    REQUIRE(bold.size().width > 0.0f);

    // 두 문단에서 둘째 문단의 기울임만 바뀌면 그 문단만 다시 shape한다.
    luil::clear_text_layout_cache();
    const std::u8string paragraphs { u8"alpha beta\ngamma delta" };
    luil::text_input_view two { .text = paragraphs };
    luil::text_area_config shared {};
    shared.wrap = false;
    shared.font_size = 20.0f;
    shared.wrap_cache = std::make_shared<luil::text_area_wrap_cache>();
    const auto misses_after = [&](const std::vector<luil::text_span>& spans) {
        luil::text_area_config next { shared };
        next.spans = std::make_shared<const std::vector<luil::text_span>>(spans);
        const auto before { luil::text_layout_cache_usage().misses };
        luil::text_area_element element { { luil::application_element_kind(3) }, two, std::move(next) };
        element.arrange({ { 0.0f, 0.0f, 500.0f, 100.0f } });
        return luil::text_layout_cache_usage().misses - before;
    };
    const auto cold { misses_after({}) };
    const auto second_italic { misses_after({ { 11, 16, luil::text_color_role::comment, false, luil::text_background_role::none, true } }) };
    REQUIRE(cold > 0u);
    REQUIRE(second_italic > 0u);
    REQUIRE(second_italic < cold);
    // 같은 구간으로 다시 배치하면 아무것도 다시 shape하지 않는다.
    REQUIRE(misses_after({ { 11, 16, luil::text_color_role::comment, false, luil::text_background_role::none, true } }) == 0u);
    // 색만 바뀌면 배치에 걸리지 않는다. 구문 색은 캐시를 무효로 하지 않는다.
    REQUIRE(misses_after({ { 11, 16, luil::text_color_role::keyword, false, luil::text_background_role::none, true } }) == 0u);
}

TEST_CASE("Native layouts keep line break policies apart and cut at break opportunities", "[ui][text-layout][native][line-break]")
{
    const auto face { luil::configured_ui_typeface() };
    REQUIRE(face != nullptr);
    const SkFont font { face, 18.0f };
    luil::clear_text_layout_cache();
    const std::u8string text { u8"설정을 저장했습니다. 東京「大阪」です。 alpha-beta https://example.com/a/b 가나다라마바사아자차카타파하" };
    luil::text_layout_request words { .text = text, .width = 120.0f, .wrap = true };
    luil::text_layout_request syllables { words };
    syllables.line_break = luil::text::line_break_policy::unicode;
    // 정책만 다른 두 요청은 cache에서 따로 miss다. 같은 요청은 맞는다.
    const auto first { luil::make_font_text_layout(words, font) };
    const auto second { luil::make_font_text_layout(syllables, font) };
    REQUIRE(luil::text_layout_cache_usage().misses == 2);
    REQUIRE(luil::text_layout_cache_usage().entries == 2);
    REQUIRE(luil::make_font_text_layout(words, font).caret_stops().data() == first.caret_stops().data());
    REQUIRE(luil::text_layout_cache_usage().hits == 1);
    // 접지 않는 요청은 정책이 달라도 한 항목이다.
    luil::text_layout_request plain { .text = text };
    luil::text_layout_request plain_unicode { plain };
    plain_unicode.line_break = luil::text::line_break_policy::unicode;
    REQUIRE(luil::make_font_text_layout(plain, font).caret_stops().data() == luil::make_font_text_layout(plain_unicode, font).caret_stops().data());

    // 실제 글꼴로 접은 자리는 후보이거나, 후보가 없는 줄의 비상 분할(글자소 경계)이다.
    const auto boundaries { luil::text::grapheme_boundaries(text) };
    for (const auto& [layout, policy] : { std::pair { first, words.line_break }, std::pair { second, syllables.line_break } })
    {
        const auto opportunities { luil::text::line_break_opportunities(text, policy) };
        const auto is_opportunity = [&opportunities](const std::size_t at) {
            return std::any_of(opportunities.begin(), opportunities.end(), [at](const auto& item) { return item.offset == at; });
        };
        REQUIRE(layout.lines().size() > 2);
        for (const auto& row : layout.lines())
        {
            REQUIRE(std::binary_search(boundaries.begin(), boundaries.end(), row.end));
            if (row.wrapped == false || is_opportunity(row.end))
                continue;
            // 비상 분할이면 그 줄 안(처음 뒤)에 후보가 없다.
            REQUIRE(std::none_of(opportunities.begin(), opportunities.end(), [&row](const auto& item) { return item.offset > row.begin && item.offset < row.end; }));
        }
        // 줄 경계 offset의 caret이 제 줄로 돌아온다.
        for (std::size_t index { 0 }; index < layout.lines().size(); ++index)
        {
            const auto& row { layout.lines()[index] };
            REQUIRE(layout.line_at(row.begin) == index);
            if (row.wrapped)
                REQUIRE(layout.line_at(row.end, true) == index);
        }
    }
}

TEST_CASE("A code span lays out in the code face and keeps its own wrap cache entry", "[ui][text-layout][native][rich-text]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("The configured application retains the legacy text input path");

    // 코드 구간의 배치 폭이 `styles { code }` 요청의 폭과 같고, 보통 face의 폭과 다르다.
    const std::u8string text { u8"office text" };
    luil::text_input_view view { .text = text };
    luil::text_area_config config {};
    config.wrap = false;
    config.font_size = 20.0f;
    luil::text_span code_span { 0, 6 };
    code_span.code = true;
    config.spans = std::make_shared<const std::vector<luil::text_span>>(std::vector<luil::text_span> { code_span });
    luil::text_area_element document { { luil::application_element_kind(2) }, view, config };
    document.arrange({ { 0.0f, 0.0f, 500.0f, 100.0f } });
    const auto code { luil::make_text_layout({ .text = text, .font_size = 20.0f, .styles = { { 0, 6, false, false, true } } }) };
    const auto plain { luil::make_text_layout({ .text = text, .font_size = 20.0f }) };
    const auto start { document.text_span_bounds({ text, 0, 0, 0 }, luil::default_text_measurer()) };
    const auto end { document.text_span_bounds({ text, 0, text.size(), text.size() }, luil::default_text_measurer()) };
    REQUIRE(start.has_value());
    REQUIRE(end.has_value());
    REQUIRE(end->x - start->x == Catch::Approx(code.size().width));
    // 시험 실행의 글꼴 설정이 코드 글꼴을 따로 두지 않으면 같은 face라 폭도 같다. 다른 face일 때만 폭이 갈린다.
    const auto ui_face { luil::configured_ui_typeface() };
    const auto code_face { luil::configured_code_typeface() };
    if (ui_face != nullptr && code_face != nullptr && ui_face->uniqueID() != code_face->uniqueID())
        REQUIRE(code.size().width != Catch::Approx(plain.size().width));

    // 같은 글의 문단이 코드 구간만 다르면 wrap cache가 따로 쥔다. 코드 face는 advance를 바꾼다.
    const std::u8string paragraphs { u8"abc\nabc\nabc" };
    luil::text_area_config repeated {};
    repeated.wrap = false;
    repeated.font_size = 20.0f;
    repeated.wrap_cache = std::make_shared<luil::text_area_wrap_cache>();
    luil::text_span middle { 4, 7 };
    middle.code = true;
    repeated.spans = std::make_shared<const std::vector<luil::text_span>>(std::vector<luil::text_span> { middle });
    luil::text_area_element three { { luil::application_element_kind(3) }, luil::text_input_view { .text = paragraphs }, repeated };
    three.arrange({ { 0.0f, 0.0f, 500.0f, 100.0f } });
    REQUIRE(repeated.wrap_cache->size() == 2u);
    // 밑줄은 폭을 바꾸지 않아 배치에 싣지 않는다. 밑줄만 다른 문단은 한 항목이다.
    luil::text_area_config underlined { repeated };
    underlined.wrap_cache = std::make_shared<luil::text_area_wrap_cache>();
    luil::text_span line { 4, 7 };
    line.underline = true;
    underlined.spans = std::make_shared<const std::vector<luil::text_span>>(std::vector<luil::text_span> { line });
    luil::text_area_element lined { { luil::application_element_kind(3) }, luil::text_input_view { .text = paragraphs }, underlined };
    lined.arrange({ { 0.0f, 0.0f, 500.0f, 100.0f } });
    REQUIRE(underlined.wrap_cache->size() == 1u);
}

TEST_CASE("An underline span draws a line under its glyphs in the span color", "[ui][text-layout][native][rich-text][raster]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("The configured application retains the legacy text input path");

    // 강조색 구간이라 글자와 밑줄이 글로 읽히는 강조색(`link_foreground`)이다. 밑줄이 있으면 그 색 화소가 그만큼 는다.
    const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
    const auto accent_pixels = [&](const bool underline) {
        luil::text_span span { 0, 6, luil::text_color_role::accent };
        span.underline = underline;
        luil::text_area_config config {};
        config.spans = std::make_shared<const std::vector<luil::text_span>>(std::vector<luil::text_span> { span });
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::text_area_element>(luil::ui_element_id { luil::application_element_kind(4) }, luil::text_input_view { .text = u8"office" }, std::move(config)), { 0.0f, 0.0f, 400.0f, 200.0f }, 2.0f) };
        luil::testing::raster_frame frame { 400, 200, palette };
        frame.draw(tree, luil::interaction_snapshot {});
        return frame.count_color({ 0.0f, 0.0f, 400.0f, 200.0f }, palette.link_foreground);
    };
    const int plain { accent_pixels(false) };
    const int lined { accent_pixels(true) };
    // 글 폭이 수십 물리 픽셀이고 밑줄은 2 물리 픽셀 두께라 적어도 그 폭만큼 는다.
    REQUIRE(lined > plain + 40);
}

TEST_CASE("Shaped Korean Latin and Arabic inputs move in visual order and preserve reversed selection", "[ui][text-layout][native][bidi]")
{
    if (!luil::ui_text_shaping_enabled())
        SKIP("Text shaping is disabled");

    const std::u8string text { u8"한A ابجد B" };
    const auto first { text.find(u8"ب") };
    const auto second { text.find(u8"ج") };
    const luil::text_input_view value { .text = text, .caret = second, .anchor = first };
    const luil::ui_element_id id { luil::application_element_kind(1), u8"mixed" };
    luil::text_input_element field { id, value, {} };
    field.arrange({ .slot = { 0.0f, 0.0f, 500.0f, 32.0f } });
    const auto right { field.visual_caret_step(true, true) };
    REQUIRE(right.has_value());
    REQUIRE(right->offset == first);
    REQUIRE(field.visual_caret_step(false, false)->offset == second);
    REQUIRE(field.visual_caret_step(true, false)->offset == first);
    luil::text_area_element area { id, value, {} };
    area.arrange({ .slot = { 0.0f, 0.0f, 500.0f, 100.0f } });
    REQUIRE(area.visual_caret_step(true, true) == right);
    const auto left { area.visual_caret_step(false, true) };
    REQUIRE(left.has_value());
    REQUIRE(left->offset == text.find(u8"د"));
}

TEST_CASE("RTL arrows cross explicit and wrapped rows from their visual edges", "[ui][text-layout][native][bidi]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    for (const bool wrap : { false, true })
    {
        const std::u8string text { wrap ? u8"אבגדאבגדאבגדאבגדאבגדאבגדאבגדאבגד" : u8"אבגד\nהוזח" };
        const luil::ui_element_id id { luil::application_element_kind(1), u8"rtl" };
        luil::text_area_config config {};
        config.font_size = 20.0f;
        config.wrap = wrap;
        const float width { wrap ? 100.0f : 500.0f };
        luil::text_area_element start { id, { .text = text }, config };
        start.arrange({ .slot = { 0.0f, 0.0f, width, 200.0f } });
        const auto rows { start.text_line_starts() };
        REQUIRE(rows.size() > 1u);
        REQUIRE(start.visual_caret_step(true, false) == luil::text_caret_position {});
        const luil::text_caret_position end { wrap ? rows[1] : rows[1] - 1u, wrap };
        const luil::text_caret_position next { rows[1] };
        const auto step = [&](const luil::text_caret_position from, const bool right, const bool extend) {
            const luil::text_input_view value { .text = text, .caret = from.offset, .anchor = from.offset, .caret_upstream = from.upstream };
            luil::text_area_element area { id, value, config };
            area.arrange({ .slot = { 0.0f, 0.0f, width, 200.0f } });
            return area.visual_caret_step(right, extend);
        };
        for (const bool extend : { false, true })
        {
            REQUIRE(step(end, false, extend) == next);
            REQUIRE(step(next, true, extend) == end);
        }
    }
}

TEST_CASE("Visible native text ranges preserve gaps in bidirectional rows", "[ui][text-layout][native][bidi]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    const std::u8string text { u8"ab אבג cd" };
    luil::text_area_config config {};
    config.font_size = 20.0f;
    luil::text_area_element field { { luil::application_element_kind(1), u8"bidi" }, { .text = text }, config };
    field.arrange({ .slot = { 0.0f, 0.0f, 500.0f, 100.0f } });
    const auto row { field.line_rect(0) };
    REQUIRE(row.has_value());
    const auto layout { luil::make_text_layout({ .text = text, .font_size = config.font_size }) };
    const auto get_cluster = [&](const std::size_t begin) {
        const auto clusters { layout.clusters() };
        const auto found { std::find_if(clusters.begin(), clusters.end(), [begin](const auto& cluster) { return cluster.begin == begin; }) };
        REQUIRE(found != clusters.end());
        return *found;
    };

    const auto space { get_cluster(2) };
    const auto gimel { get_cluster(7) };
    REQUIRE(gimel.rtl);
    const float left { (space.left + space.right) * 0.5f };
    const float right { (gimel.left + gimel.right) * 0.5f };
    REQUIRE(left < right);
    const auto ranges { luil::visible_text_ranges::of(field, { row->x + left, row->y, right - left, row->height }) };
    REQUIRE(ranges.size() == 2);
    CHECK(ranges[0].begin == 2);
    CHECK(ranges[0].end == 3);
    CHECK(ranges[1].begin == 7);
    CHECK(ranges[1].end == 9);
}

namespace {
    // 입력 칸을 그린 그림과 그 첫 줄의 글자 자리다. 좌표는 물리 픽셀이다.
    //  - 글자마다 가운데 열을 본다. 바탕은 글자가 닿지 않는 줄 맨 위에서, 밑줄은 기준선 아래의 제 자리에서 읽는다.
    struct drawn_row
    {
        static constexpr float scale { 2.0f };

        explicit drawn_row(const luil::ui_color_palette& palette)
            : frame { 500, 200, palette, scale }
        {
        }

        [[nodiscard]] int column(const luil::text_layout_cluster& cluster) const
        {
            return static_cast<int>(row.x + (cluster.left + cluster.right) * 0.5f);
        }
        [[nodiscard]] luil::ui_color fill(const luil::text_layout_cluster& cluster) const
        {
            return frame.pixel_at(column(cluster), static_cast<int>(row.y) + 1);
        }
        // 기준선에서 `offset` 논리 픽셀 아래에 그은 선의 색이다.
        [[nodiscard]] luil::ui_color line(const luil::text_layout_cluster& cluster, const float offset) const
        {
            return frame.pixel_at(column(cluster), static_cast<int>(row.y + layout.lines().front().baseline + offset * scale) + 1);
        }
        // 기준선 위의 글자 자리에 선 `color`의 화소 수다. 이웃 글자가 넘어온 가장자리는 뺀다.
        [[nodiscard]] int ink(const luil::text_layout_cluster& cluster, const luil::ui_color color) const
        {
            return frame.count_color({ row.x + cluster.left + 2.0f, row.y, cluster.right - cluster.left - 4.0f, layout.lines().front().baseline }, color);
        }
        [[nodiscard]] bool on_link(const luil::text_layout_cluster& cluster) const
        {
            const auto* const hit { tree->hit_test(row.x + (cluster.left + cluster.right) * 0.5f, row.y + row.height * 0.5f) };
            return hit != nullptr && hit->id().kind == luil::ui_element_kind::text_link;
        }

        std::optional<luil::ui_tree> tree {};
        luil::rect_f row {};
        luil::text_layout layout {};
        luil::testing::raster_frame frame;
    };

    struct drawn_text_area : drawn_row
    {
        drawn_text_area(luil::text_input_view view, luil::text_area_config config, const luil::ui_color_palette& palette)
            : drawn_row { palette }
        {
            config.font_size = 20.0f;
            config.wrap = false;
            const std::u8string text { view.displayed_text() };
            const std::u8string first { text.substr(0, text.find(u8'\n')) };
            std::vector<luil::text_layout_style> styles {};
            if (config.spans != nullptr)
                for (const auto& span : *config.spans)
                    if (span.code)
                        styles.push_back({ span.begin, std::min(span.end, first.size()), false, false, true });

            tree.emplace(luil::make_arranged_tree(
                std::make_unique<luil::text_area_element>(luil::ui_element_id { luil::application_element_kind(1), u8"mixed" }, std::move(view), std::move(config)),
                { 0.0f, 0.0f, 500.0f, 200.0f }, scale));
            row = *static_cast<const luil::text_area_element&>(*tree->root()).line_rect(0);
            layout = luil::make_text_layout({ .text = first, .font_size = luil::scaled_font_size(20.0f, scale), .line_height = row.height, .styles = std::move(styles) });
            frame.draw(*tree, luil::interaction_snapshot {});
        }
    };

    // 글이 칸 안에 다 드는 한 줄 칸이다. 줄의 왼쪽 끝은 글 처음의 caret 자리에서 거꾸로 구한다.
    struct drawn_text_input : drawn_row
    {
        drawn_text_input(luil::text_input_view view, luil::text_input_config config, const luil::ui_color_palette& palette)
            : drawn_row { palette }
        {
            config.font_size = 20.0f;
            const std::u8string text { view.displayed_text() };
            tree.emplace(luil::make_arranged_tree(
                std::make_unique<luil::text_input_element>(luil::ui_element_id { luil::application_element_kind(1), u8"mixed" }, std::move(view), std::move(config)),
                { 0.0f, 0.0f, 500.0f, 80.0f }, scale));
            row = *tree->root()->text_span_bounds({ text, 0, 0, 0 }, luil::default_text_measurer());
            layout = luil::make_text_layout({ .text = text, .font_size = luil::scaled_font_size(20.0f, scale), .line_height = row.height });
            row.x -= layout.caret_rect(0).x;
            row.width = layout.size().width;
            frame.draw(*tree, luil::interaction_snapshot {});
        }
    };

    // 글이 칸보다 길어 caret을 따라 가로로 흘린 한 줄 칸이다. 칸은 물리 [60, 360)이라 양옆에 칸 밖의 자리가 남는다.
    struct scrolled_text_input : drawn_row
    {
        static constexpr float field_left { 60.0f };
        static constexpr float field_right { 360.0f };

        scrolled_text_input(const std::u8string& text, const std::size_t caret, luil::text_input_config config, const luil::ui_color_palette& palette)
            : drawn_row { palette }
        {
            config.font_size = 20.0f;
            tree.emplace(luil::make_arranged_tree(
                std::make_unique<luil::text_input_element>(luil::ui_element_id { luil::application_element_kind(1), u8"mixed" }, luil::text_input_view { .text = text, .caret = caret, .anchor = caret }, std::move(config)),
                { field_left, 0.0f, field_right - field_left, 80.0f }, scale));
            row = *tree->root()->text_span_bounds({ text, caret, 0, 0 }, luil::default_text_measurer());
            layout = luil::make_text_layout({ .text = text, .font_size = luil::scaled_font_size(20.0f, scale), .line_height = row.height });
            row.x -= layout.caret_rect(0).x;
            row.width = layout.size().width;
            frame.draw(*tree, luil::interaction_snapshot {});
        }
    };

    [[nodiscard]] luil::ui_color_palette range_palette()
    {
        luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
        palette.primary_foreground = 0xFFFFFFFFu;
        palette.link_foreground = 0xFFFF0000u;
        palette.accent = 0xFF00FF00u;
        palette.document_search_background = 0xFF204060u;
        palette.document_search_foreground = 0xFFFFFF00u;
        palette.document_added_background = 0xFF206040u;
        palette.raised_background = 0xFF402060u;
        return palette;
    }

    template<typename value_type>
    [[nodiscard]] std::shared_ptr<const std::vector<value_type>> shared_list(std::vector<value_type> values)
    {
        return std::make_shared<const std::vector<value_type>>(std::move(values));
    }

    // 글의 모든 글자소 구간을 부른다.
    template<typename check_function>
    void for_each_range(const std::u8string_view text, check_function&& check)
    {
        const auto boundaries { luil::text::grapheme_boundaries(text) };
        for (std::size_t first { 0 }; first + 1 < boundaries.size(); ++first)
            for (std::size_t last { first + 1 }; last < boundaries.size(); ++last)
                check(boundaries[first], boundaries[last]);
    }

    // 원문의 한 구간이 화면에서 둘로 갈라지는 줄, 오른쪽에서 왼쪽으로만 쓰는 줄, 왼쪽에서 오른쪽으로만 쓰는 줄이다.
    const std::vector<std::u8string> direction_rows { u8"ab אבג cd", u8"אבג ab דהו", u8"אבגד", u8"ab cd" };
}

TEST_CASE("Text area range backgrounds cover only the glyphs of the range in a bidirectional row", "[ui][text-layout][native][bidi][text-area][raster]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    const auto palette { range_palette() };
    for (const auto& text : direction_rows)
        for_each_range(text, [&](const std::size_t begin, const std::size_t end) {
            const auto check = [&](luil::text_area_config config, const luil::ui_color background) {
                const drawn_text_area area { { .text = text }, std::move(config), palette };
                for (const auto& cluster : area.layout.clusters())
                {
                    CAPTURE(begin, end, cluster.begin, cluster.left, cluster.right, background);
                    CHECK((area.fill(cluster) == background) == (cluster.begin >= begin && cluster.begin < end));
                }
            };

            luil::text_area_config searched {};
            searched.highlights = { { begin, end } };
            check(std::move(searched), palette.document_search_background);

            luil::text_span added { begin, end };
            added.background = luil::text_background_role::added;
            luil::text_area_config changed {};
            changed.spans = shared_list<luil::text_span>({ added });
            check(std::move(changed), palette.document_added_background);

            luil::text_span code { begin, end };
            code.code = true;
            luil::text_area_config coded {};
            coded.spans = shared_list<luil::text_span>({ code });
            check(std::move(coded), palette.raised_background);
        });
}

TEST_CASE("Text area links and underlines follow their glyphs in a bidirectional row", "[ui][text-layout][native][bidi][text-area][link][raster]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    const auto palette { range_palette() };
    for (const auto& text : direction_rows)
        for_each_range(text, [&](const std::size_t begin, const std::size_t end) {
            const auto inside = [&](const luil::text_layout_cluster& cluster) { return cluster.begin >= begin && cluster.begin < end; };

            // 링크는 글자색, 밑줄, 누르는 자리가 모두 같은 글자에 선다.
            luil::text_area_config linked {};
            linked.links = shared_list<luil::text_link>({ { begin, end, u8"https://a.b" } });
            const drawn_text_area link { { .text = text }, std::move(linked), palette };
            for (const auto& cluster : link.layout.clusters())
            {
                CAPTURE(begin, end, cluster.begin, cluster.left, cluster.right);
                CHECK(link.on_link(cluster) == inside(cluster));
                CHECK((link.line(cluster, 1.0f) == palette.link_foreground) == inside(cluster));
                if (text[cluster.begin] == u8' ')
                    continue;
                CHECK((link.ink(cluster, palette.link_foreground) > 0) == inside(cluster));
                CHECK((link.ink(cluster, palette.primary_foreground) > 0) == (inside(cluster) == false));
            }

            // 검색 결과의 글자색도 구간의 글자에만 선다.
            luil::text_area_config searched {};
            searched.highlights = { { begin, end } };
            const drawn_text_area match { { .text = text }, std::move(searched), palette };
            for (const auto& cluster : match.layout.clusters())
            {
                CAPTURE(begin, end, cluster.begin, cluster.left, cluster.right);
                if (text[cluster.begin] != u8' ')
                    CHECK((match.ink(cluster, palette.document_search_foreground) > 0) == inside(cluster));
            }

            luil::text_span line { begin, end, luil::text_color_role::accent };
            line.underline = true;
            luil::text_area_config lined {};
            lined.spans = shared_list<luil::text_span>({ line });
            const drawn_text_area underline { { .text = text }, std::move(lined), palette };
            const drawn_text_area composition { { .composing = true, .composition_text = text, .composing_begin = begin, .composing_end = end }, {}, palette };
            for (const auto& cluster : underline.layout.clusters())
            {
                CAPTURE(begin, end, cluster.begin, cluster.left, cluster.right);
                CHECK((underline.line(cluster, 1.0f) == palette.link_foreground) == inside(cluster));
                CHECK((composition.line(cluster, 2.0f) == palette.accent) == inside(cluster));
            }
        });
}

TEST_CASE("Text input links and composition underlines follow their glyphs in a bidirectional row", "[ui][text-layout][native][bidi][text-field][link][raster]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    const auto palette { range_palette() };
    for (const auto& text : direction_rows)
        for_each_range(text, [&](const std::size_t begin, const std::size_t end) {
            const auto inside = [&](const luil::text_layout_cluster& cluster) { return cluster.begin >= begin && cluster.begin < end; };

            // 링크는 글자색, 밑줄, 누르는 자리가 모두 같은 글자에 선다.
            luil::text_input_config linked {};
            linked.links = shared_list<luil::text_link>({ { begin, end, u8"https://a.b" } });
            const drawn_text_input link { { .text = text }, std::move(linked), palette };
            const drawn_text_input composition { { .composing = true, .composition_text = text, .composing_begin = begin, .composing_end = end }, {}, palette };
            for (const auto& cluster : link.layout.clusters())
            {
                CAPTURE(begin, end, cluster.begin, cluster.left, cluster.right);
                CHECK(link.on_link(cluster) == inside(cluster));
                CHECK((link.line(cluster, 1.0f) == palette.link_foreground) == inside(cluster));
                CHECK((composition.line(cluster, 2.0f) == palette.accent) == inside(cluster));
                if (text[cluster.begin] == u8' ')
                    continue;
                CHECK((link.ink(cluster, palette.link_foreground) > 0) == inside(cluster));
                CHECK((link.ink(cluster, palette.primary_foreground) > 0) == (inside(cluster) == false));
            }
        });
}

TEST_CASE("Text input links stay on their glyphs when a long right-to-left row is scrolled", "[ui][text-layout][native][bidi][text-field][link][raster]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    const auto palette { range_palette() };
    const std::vector<std::u8string> words { u8"אבג", u8"דהו", u8"ab", u8"זחט", u8"يكل", u8"مرحبا", u8"cd", u8"מנס", u8"עפצ", u8"קרש" };
    std::u8string text {};
    std::vector<luil::text_link> links {};
    for (std::size_t at { 0 }; at < words.size(); ++at)
    {
        if (at > 0)
            text += u8' ';
        // 낱말 하나 걸러 링크다.
        if (at % 2 == 0)
            links.push_back({ text.size(), text.size() + words[at].size(), u8"https://a.b" });
        text += words[at];
    }
    const auto linked_at = [&links](const std::size_t at) {
        return std::any_of(links.begin(), links.end(), [at](const luil::text_link& link) { return at >= link.begin && at < link.end; });
    };

    int scrolled { 0 };
    int shown_links { 0 };
    int hidden_links { 0 };
    for (const std::size_t caret : { std::size_t { 0 }, text.size() / 2, text.size() })
    {
        luil::text_input_config config {};
        config.links = shared_list<luil::text_link>(links);
        const scrolled_text_input drawn { text, caret, std::move(config), palette };
        REQUIRE(drawn.layout.size().width > scrolled_text_input::field_right - scrolled_text_input::field_left);
        if (drawn.row.x < scrolled_text_input::field_left)
            ++scrolled;
        // 칸 밖에는 링크의 글자도 밑줄도 새지 않는다.
        CHECK(drawn.frame.count_color({ 0.0f, 0.0f, scrolled_text_input::field_left, 80.0f }, palette.link_foreground) == 0);
        CHECK(drawn.frame.count_color({ scrolled_text_input::field_right, 0.0f, 500.0f - scrolled_text_input::field_right, 80.0f }, palette.link_foreground) == 0);
        for (const auto& cluster : drawn.layout.clusters())
        {
            if (text[cluster.begin] == u8' ')
                continue;
            const float left { drawn.row.x + cluster.left };
            const float right { drawn.row.x + cluster.right };
            CAPTURE(caret, cluster.begin, left, right);
            // 안쪽 여백에 걸친 글자는 잘리므로 보지 않는다.
            if (left >= scrolled_text_input::field_left + 20.0f && right <= scrolled_text_input::field_right - 20.0f)
            {
                const bool inside { linked_at(cluster.begin) };
                shown_links += inside ? 1 : 0;
                CHECK(drawn.on_link(cluster) == inside);
                CHECK((drawn.line(cluster, 1.0f) == palette.link_foreground) == inside);
                CHECK((drawn.ink(cluster, palette.link_foreground) > 0) == inside);
                CHECK((drawn.ink(cluster, palette.primary_foreground) > 0) == (inside == false));
            }
            else if (right <= scrolled_text_input::field_left || left >= scrolled_text_input::field_right)
            {
                hidden_links += linked_at(cluster.begin) ? 1 : 0;
                CHECK(drawn.on_link(cluster) == false);
            }
        }
    }
    CHECK(scrolled > 0);
    CHECK(shown_links > 0);
    CHECK(hidden_links > 0);
}

TEST_CASE("Text span bounds hold every glyph of the range in a bidirectional row", "[ui][text-layout][native][bidi][text-area][text-field]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    const auto palette { range_palette() };
    for (const auto& text : direction_rows)
    {
        const drawn_text_area area { { .text = text + u8"\ncd" }, {}, palette };
        const drawn_text_input input { { .text = text }, {}, palette };
        const auto check = [&](const drawn_row& drawn, const std::u8string& document, const std::size_t begin, const std::size_t end) {
            float left { std::numeric_limits<float>::max() };
            float right { std::numeric_limits<float>::lowest() };
            for (const auto& cluster : drawn.layout.clusters())
                if (cluster.begin >= begin && cluster.begin < end)
                {
                    left = std::min(left, cluster.left);
                    right = std::max(right, cluster.right);
                }
            const auto bounds { drawn.tree->root()->text_span_bounds({ document, 0, begin, end }, luil::default_text_measurer()) };
            CAPTURE(begin, end);
            REQUIRE(bounds.has_value());
            CHECK(bounds->x == Catch::Approx(drawn.row.x + left));
            CHECK(bounds->x + bounds->width == Catch::Approx(drawn.row.x + right));
            CHECK(bounds->y == drawn.row.y);
            CHECK(bounds->height == drawn.row.height);
        };
        for_each_range(text, [&](const std::size_t begin, const std::size_t end) {
            check(area, text + u8"\ncd", begin, end);
            check(input, text, begin, end);
        });
        // 다음 줄로 넘어가는 구간은 시작한 줄의 끝까지다.
        check(area, text + u8"\ncd", 0, text.size() + 2);

        // 빈 구간은 caret 자리다.
        for (const auto at : luil::text::grapheme_boundaries(text))
        {
            const auto in_area { area.tree->root()->text_span_bounds({ text + u8"\ncd", 0, at, at }, luil::default_text_measurer()) };
            const auto in_input { input.tree->root()->text_span_bounds({ text, 0, at, at }, luil::default_text_measurer()) };
            CAPTURE(at);
            CHECK(in_area->x == Catch::Approx(area.row.x + area.layout.caret_rect(at).x));
            CHECK(in_area->width == 0.0f);
            CHECK(in_input->x == Catch::Approx(input.row.x + input.layout.caret_rect(at).x));
            CHECK(in_input->width == 0.0f);
        }
    }
}

TEST_CASE("A text area range over a line break marks the break at the right edge of a bidirectional row", "[ui][text-layout][native][bidi][text-area][raster]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    auto palette { range_palette() };
    palette.selection_background = 0xFF604020u;
    for (const auto& text : direction_rows)
        for (const auto begin : luil::text::grapheme_boundaries(text))
        {
            const std::u8string document { text + u8"\ncd" };
            const std::size_t end { text.size() + 1 };
            const auto check = [&](luil::text_input_view view, luil::text_area_config config, const luil::ui_color background) {
                const drawn_text_area area { std::move(view), std::move(config), palette };
                for (const auto& cluster : area.layout.clusters())
                {
                    CAPTURE(begin, cluster.begin, cluster.left, cluster.right, background);
                    CHECK((area.fill(cluster) == background) == (cluster.begin >= begin));
                }

                // 줄 바꿈 칸은 4 논리 픽셀이고 줄의 오른쪽 끝에 붙는다. 검색, 구간, 선택의 바탕이 모두 같은 자리다.
                CAPTURE(begin, background);
                const float edge { area.row.x + area.layout.size().width };
                const int top { static_cast<int>(area.row.y) + 1 };
                CHECK(area.frame.pixel_at(static_cast<int>(edge + 4.0f), top) == background);
                CHECK(area.frame.pixel_at(static_cast<int>(edge + 10.0f), top) != background);
            };

            luil::text_area_config searched {};
            searched.highlights = { { begin, end } };
            check({ .text = document }, std::move(searched), palette.document_search_background);

            luil::text_span added { begin, end };
            added.background = luil::text_background_role::added;
            luil::text_area_config changed {};
            changed.spans = shared_list<luil::text_span>({ added });
            check({ .text = document }, std::move(changed), palette.document_added_background);

            check({ .text = document, .caret = end, .anchor = begin }, {}, palette.selection_background);
        }
}

namespace {
    // 흰 바탕에 빨강과 파랑으로 나눠 그린 글의 화소다.
    struct ink_count
    {
        int red { 0 };
        int blue { 0 };
    };
    struct two_tone_canvas
    {
        static constexpr float left { 20.0f };
        static constexpr float top { 10.0f };

        void draw(const luil::text_layout& layout, const SkColor color, const std::size_t begin, const std::size_t end)
        {
            SkPaint paint {};
            paint.setAntiAlias(true);
            paint.setColor(color);
            luil::draw_text_layout(canvas, layout, { left, top }, paint, begin, end);
        }

        // 배치의 [from, to) 열에 선 잉크다.
        [[nodiscard]] ink_count ink(const float from, const float to) const
        {
            ink_count result {};
            for (int y { 0 }; y < bitmap.height(); ++y)
                for (int x { static_cast<int>(left + from) }; x < static_cast<int>(left + to); ++x)
                {
                    const SkColor color { bitmap.getColor(x, y) };
                    result.red += SkColorGetR(color) > SkColorGetB(color) ? 1 : 0;
                    result.blue += SkColorGetB(color) > SkColorGetR(color) ? 1 : 0;
                }
            return result;
        }

        [[nodiscard]] static SkBitmap allocated()
        {
            SkBitmap bitmap {};
            bitmap.allocN32Pixels(600, 120);
            bitmap.eraseColor(SK_ColorWHITE);
            return bitmap;
        }

        SkBitmap bitmap { allocated() };
        SkCanvas canvas { bitmap };
    };
}

TEST_CASE("Partial drawing keeps every glyph of a bidirectional row in its own color", "[ui][text-layout][native][bidi]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    for (const std::u8string& text : { std::u8string { u8"ab אבג cd" }, std::u8string { u8"אבג ab דהו" }, std::u8string { u8"ab cd" } })
    {
        const auto layout { luil::make_text_layout({ .text = text, .font_size = 40.0f }) };
        REQUIRE(layout.lines().size() == 1);
        two_tone_canvas whole {};
        whole.draw(layout, SK_ColorRED, 0, text.size());
        for (const auto split : luil::text::grapheme_boundaries(text))
        {
            two_tone_canvas parts {};
            parts.draw(layout, SK_ColorRED, 0, split);
            parts.draw(layout, SK_ColorBLUE, split, text.size());
            for (const auto& cluster : layout.clusters())
            {
                CAPTURE(split, cluster.begin, cluster.left, cluster.right);
                // 이웃 글자가 넘어온 가장자리는 뺀다.
                const auto expected { whole.ink(cluster.left + 2.0f, cluster.right - 2.0f) };
                const auto drawn { parts.ink(cluster.left + 2.0f, cluster.right - 2.0f) };
                if (text[cluster.begin] != u8' ')
                    REQUIRE(expected.red > 0);
                CHECK(drawn.red == (cluster.begin < split ? expected.red : 0));
                CHECK(drawn.blue == (cluster.begin < split ? 0 : expected.red));
            }
        }
    }
}

TEST_CASE("Partial drawing splits a ligature at its caret in either direction", "[ui][text-layout][native][bidi][ligature]")
{
    // 여섯 글자가 두 글자씩의 cluster 셋이다. 앞 cluster는 왼쪽에서 오른쪽, 뒤 둘은 오른쪽에서 왼쪽이라 화면에서 자리가 바뀐다.
    //  - 글꼴에 합자가 있는지에 매이지 않게 cluster를 손으로 짓고, glyph는 cluster 하나를 채우는 네모다.
    struct boxes final : luil::text_layout_draw_data
    {
        void draw(SkCanvas& canvas, const luil::zoom_point origin, const SkPaint& paint, const std::size_t begin, const std::size_t end) const override
        {
            for (std::size_t index { 0 }; index < 3; ++index)
                if (index * 2 < end && index * 2 + 2 > begin)
                    canvas.drawRect(SkRect::MakeXYWH(origin.x + lefts[index], origin.y - 20.0f, 40.0f, 20.0f), paint);
        }
        std::size_t storage_bytes() const noexcept override
        {
            return sizeof(boxes);
        }
        luil::text_layout relayout(luil::text_layout_request) const override
        {
            return {};
        }
        std::vector<float> lefts { 0.0f, 80.0f, 40.0f };
    };
    const auto shape = [](std::u8string_view, std::size_t) {
        luil::text_layout_segment segment {};
        segment.height = 30.0f;
        segment.baseline = 25.0f;
        segment.width = 120.0f;
        segment.ink_bounds = { 0.0f, -20.0f, 120.0f, 20.0f };
        segment.clusters = { { 0, 2, 0, 0.0f, 40.0f }, { 2, 4, 0, 80.0f, 120.0f, true }, { 4, 6, 0, 40.0f, 80.0f, true } };
        segment.drawing = std::make_shared<boxes>();
        return segment;
    };
    const auto layout { luil::build_text_layout({ .text = u8"abcdef" }, luil::text_layout_backend::harfbuzz, shape) };
    // 글자마다 화면에서 차지하는 20px 칸의 왼쪽이다.
    const std::vector<float> cells { 0.0f, 20.0f, 100.0f, 80.0f, 60.0f, 40.0f };
    for (std::size_t begin { 0 }; begin < 6; ++begin)
        for (std::size_t end { begin + 1 }; end <= 6; ++end)
        {
            two_tone_canvas surface {};
            surface.draw(layout, SK_ColorRED, begin, end);
            for (std::size_t letter { 0 }; letter < 6; ++letter)
            {
                CAPTURE(begin, end, letter);
                CHECK(surface.ink(cells[letter], cells[letter] + 20.0f).red == (letter >= begin && letter < end ? 400 : 0));
            }
        }
}

TEST_CASE("Wrapped right to left and mixed paragraphs stay within the requested width", "[ui][text-layout][native][bidi][line-break]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    for (const std::u8string& text : {
             std::u8string { u8"אבג דהוז חטי כלמנ סעפ צקרש תאב גדה וזחט יכל" },
             std::u8string { u8"السلام عليكم ورحمة الله وبركاته هذا نص عربي طويل" },
             std::u8string { u8"alpha אבג דהוז beta חטי כלמנ gamma סעפ 123 צקרש" },
             std::u8string { u8"אבגדהוזחטיכלמנסעפצקרשתאבגדהוזחטיכלמנ" },
         })
        for (const float width : { 60.0f, 110.0f, 200.0f })
        {
            const auto layout { luil::make_text_layout({ .text = text, .font_size = 20.0f, .width = width, .wrap = true }) };
            const auto opportunities { luil::text::line_break_opportunities(text) };
            CAPTURE(text.size(), width);
            CHECK(layout.lines().size() > 1);
            CHECK(layout.size().width <= width);
            for (const auto& row : layout.lines())
            {
                CAPTURE(row.begin, row.end);
                CHECK(row.width <= width);
                CHECK(row.width > 0.0f);
                // 줄 안에 후보가 있으면 후보에서 자른다.
                const bool at_opportunity { std::any_of(opportunities.begin(), opportunities.end(), [&row](const auto& item) { return item.offset == row.end; }) };
                const bool has_opportunity { std::any_of(opportunities.begin(), opportunities.end(), [&row](const auto& item) { return item.offset > row.begin && item.offset < row.end; }) };
                CHECK((at_opportunity || has_opportunity == false));
                // 다음 낱말이 들 자리를 남기고 접지 않는다.
                if (row.wrapped && at_opportunity)
                {
                    const auto next { std::upper_bound(opportunities.begin(), opportunities.end(), row.end, [](const auto at, const auto& item) { return at < item.offset; }) };
                    REQUIRE(next != opportunities.end());
                    std::u8string longer { text.substr(row.begin, next->offset - row.begin) };
                    while (longer.ends_with(u8' '))
                        longer.pop_back();
                    CHECK(luil::make_text_layout({ .text = longer, .font_size = 20.0f }).size().width > width - 1.0f);
                }
            }
        }
}

TEST_CASE("A markdown tooltip wraps with the wrap policy of the given style", "[ui][text-layout][native][markdown]")
{
    // 여섯 음절 낱말 여섯이다. 폭이 낱말 하나 반이면 어절에서 바꿀 때는 줄마다 한 낱말이고, 음절 사이에서 바꾸면 줄이 더 적다.
    const std::u8string word { u8"가나다라마바" };
    luil::markdown_config config { .text = word };
    for (int count { 1 }; count < 6; ++count)
        config.text += u8" " + word;
    const float width { luil::make_text_layout({ .text = word, .font_size = config.font_size }).size().width * 1.5f };
    auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
    style->text.wrap_policy = luil::text::line_break_policy::unicode;

    const luil::tooltip_config words { luil::make_markdown_tooltip(config, width) };
    const luil::tooltip_config syllables { luil::make_markdown_tooltip(config, width, {}, style) };
    CAPTURE(width);
    REQUIRE(syllables.content->root()->bounds().height < words.content->root()->bounds().height);
}

namespace {
    // 시험이 중간에 그만두어도 전역 글자 크기 표를 비운다.
    struct system_font_reset
    {
        ~system_font_reset()
        {
            static_cast<void>(luil::set_system_font_sizes({}));
        }
    };

    // 배율 2로 그린 글 tooltip의 상자와 그 안의 글이 차지하는 줄이다 (물리 픽셀).
    struct drawn_text_tooltip
    {
        int top { -1 };
        int bottom { -1 };
        int ink_top { -1 };
        int ink_bottom { -1 };
    };

    [[nodiscard]] drawn_text_tooltip draw_text_tooltip(const float small_font_size)
    {
        constexpr float scale { 2.0f };
        const luil::ui_element_id id { luil::application_element_kind(1), u8"tip" };
        auto target { std::make_unique<luil::panel_element>(id, luil::panel_config {}) };
        target->set_tooltip(u8"설명 Agj");
        target->arrange({ { 20.0f * scale, 20.0f * scale, 40.0f * scale, 10.0f * scale }, scale });
        auto root { std::make_unique<luil::panel_element>(luil::ui_element_id { luil::ui_element_kind::root }, luil::panel_config {}) };
        root->arrange({ { 0.0f, 0.0f, 400.0f * scale, 300.0f * scale }, scale });
        root->set_content(std::move(target));
        const luil::ui_tree tree { std::move(root) };

        luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
        palette.window_background = 0xFF000000u;
        palette.tooltip_background = 0xFF202080u;
        palette.tooltip_border = 0xFF808020u;
        luil::ui_metrics metrics {};
        metrics.small_font_size = small_font_size;
        luil::testing::raster_frame frame { static_cast<int>(400.0f * scale), static_cast<int>(300.0f * scale), palette, scale };
        frame.set_metrics(metrics);
        frame.set_typeface(luil::configured_ui_typeface());
        const std::chrono::steady_clock::time_point started {};
        frame.draw(tree, { .hovered = id, .hover_started_at = started }, started + luil::tooltip_delay);

        // 상자는 대상 왼쪽 끝에 맞고 3 논리 픽셀 아래에 선다. 왼쪽 여백 안의 열로 높이를 잰다.
        drawn_text_tooltip result {};
        const int left { static_cast<int>(20.0f * scale) };
        const int probe { left + 4 };
        // root panel이 창 전체를 칠하므로 바탕은 그려진 모서리에서 읽는다.
        const luil::ui_color background { frame.pixel_at(0, 0) };
        for (int y { 0 }; y < static_cast<int>(300.0f * scale); ++y)
            if (frame.pixel_at(probe, y) != background)
            {
                if (result.top < 0)
                    result.top = y;
                result.bottom = y + 1;
            }
        REQUIRE(result.top >= 0);
        int right { probe };
        while (right < static_cast<int>(400.0f * scale) && frame.pixel_at(right, result.top + 4) != background)
            ++right;
        // 테두리(배율 2에서 2픽셀) 안쪽에서 바탕이 아닌 화소가 글이다.
        for (int y { result.top + 2 }; y < result.bottom - 2; ++y)
            for (int x { left + 4 }; x < right - 4; ++x)
                if (frame.pixel_at(x, y) != palette.tooltip_background)
                {
                    if (result.ink_top < 0)
                        result.ink_top = y;
                    result.ink_bottom = y + 1;
                    break;
                }
        return result;
    }
}

TEST_CASE("The text tooltip box grows with the small font so the text stays inside it", "[ui][text-layout][native][tooltip][raster]")
{
    // 내장 글꼴 크기에서는 상자가 22 논리 픽셀 그대로다.
    const drawn_text_tooltip plain { draw_text_tooltip(luil::ui_metrics {}.small_font_size) };
    CHECK(plain.bottom - plain.top == 44);

    const auto inside = [](const drawn_text_tooltip& tip) {
        CAPTURE(tip.top, tip.ink_top, tip.ink_bottom, tip.bottom);
        CHECK(tip.bottom - tip.top > 44);
        // 글의 위아래 끝이 상자의 가장자리에 닿지 않는다 (닿으면 잘린 것이다).
        CHECK(tip.ink_top > tip.top + 2);
        CHECK(tip.ink_bottom < tip.bottom - 2);
    };
    SECTION("큰 small_font_size")
    {
        inside(draw_text_tooltip(28.0f));
    }
    SECTION("시스템 글자 배율")
    {
        std::vector<float> sizes {};
        for (int size { 0 }; size <= 64; ++size)
            sizes.push_back(static_cast<float>(size) * 2.0f);
        const system_font_reset reset {};
        REQUIRE(luil::set_system_font_sizes(std::move(sizes)));
        inside(draw_text_tooltip(luil::ui_metrics {}.small_font_size));
    }
}

namespace {
    void set_system_font_ratio(const float ratio)
    {
        std::vector<float> sizes {};
        for (int size { 0 }; size <= 64; ++size)
            sizes.push_back(static_cast<float>(size) * ratio);
        REQUIRE(luil::set_system_font_sizes(std::move(sizes)));
    }

    constexpr float area_scale { 2.0f };
    constexpr luil::rect_f area_slot { 0.0f, 0.0f, 300.0f * area_scale, 160.0f * area_scale };

    [[nodiscard]] luil::testing::raster_frame draw_text_area(const std::u8string& text, const float font_size = 0.0f, std::shared_ptr<luil::text_area_wrap_cache> cache = {})
    {
        luil::text_area_config config {};
        config.font_size = font_size;
        config.wrap_cache = std::move(cache);
        luil::text_input_view view {};
        view.text = text;
        const luil::ui_tree tree { luil::make_arranged_tree(
            std::make_unique<luil::text_area_element>(luil::ui_element_id { luil::application_element_kind(1), u8"lines" }, std::move(view), std::move(config)), area_slot, area_scale)
        };
        luil::testing::raster_frame frame { static_cast<int>(area_slot.width), static_cast<int>(area_slot.height), luil::color_palette_for(luil::color_theme::dark), area_scale };
        frame.set_typeface(luil::configured_ui_typeface());
        frame.draw(tree, luil::interaction_snapshot {});
        return frame;
    }

    // 글자가 있는 화소 줄이 이어진 덩어리의 수다. 이웃한 글 줄이 겹치거나 맞닿으면 하나로 센다.
    [[nodiscard]] int text_bands(const luil::testing::raster_frame& frame)
    {
        // 글이 닿지 않는 오른쪽 열이 그 화소 줄의 바탕이다.
        const int blank { static_cast<int>(280.0f * area_scale) };
        int bands { 0 };
        bool inside { false };
        for (int y { 4 }; y < static_cast<int>(area_slot.height) - 4; ++y)
        {
            bool ink { false };
            for (int x { 8 }; x < blank && ink == false; ++x)
                ink = frame.pixel_at(x, y) != frame.pixel_at(blank, y);
            if (ink && inside == false)
                ++bands;
            inside = ink;
        }
        return bands;
    }
}

TEST_CASE("The lines of a text area stay apart at large system text sizes", "[ui][text-layout][native][text-area][font-scale][raster]")
{
    const system_font_reset reset {};
    for (const float ratio : { 1.0f, 1.5f, 2.0f, 2.25f })
    {
        CAPTURE(ratio);
        set_system_font_ratio(ratio);
        // 세로 줄(`|`)이 글자의 위 끝과 아래 끝을 이어 한 줄이 한 덩어리다.
        REQUIRE(text_bands(draw_text_area(u8"|뷁gjpq")) == 1);
        CHECK(text_bands(draw_text_area(u8"|뷁gjpq\n|뷁gjpq\n|뷁gjpq")) == 3);
    }
}

TEST_CASE("A text area cache redraws its lines when only the line height changes", "[ui][text-layout][native][text-area][font-scale][raster]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    // 배율 2의 11과 배율 1의 22는 글자 크기가 같고 줄 높이만 다르다.
    const std::u8string text { u8"뷁gjpq\nAgj" };
    const system_font_reset reset {};
    const auto cache { std::make_shared<luil::text_area_wrap_cache>() };
    set_system_font_ratio(2.0f);
    static_cast<void>(draw_text_area(text, 11.0f, cache));
    set_system_font_ratio(1.0f);
    const auto cached { draw_text_area(text, 22.0f, cache) };
    const auto fresh { draw_text_area(text, 22.0f) };
    int different { 0 };
    for (int y { 0 }; y < static_cast<int>(area_slot.height); ++y)
        for (int x { 0 }; x < static_cast<int>(area_slot.width); ++x)
            different += cached.pixel_at(x, y) != fresh.pixel_at(x, y) ? 1 : 0;
    CHECK(different == 0);
}

TEST_CASE("A markdown cache draws the same picture as a new layout right after the system text size changes", "[ui][text-layout][native][markdown][cache][font-scale][raster]")
{
    constexpr float scale { 2.0f };
    constexpr luil::rect_f slot { 0.0f, 0.0f, 300.0f * scale, 300.0f * scale };
    const auto draw = [&](const std::shared_ptr<luil::markdown_cache>& cache) {
        luil::markdown_config config { .text = u8"# 제목 One\n\n본문 body with **bold**, `code` and a [link](app:x) that wraps over lines\n\n```\ncode();\n```\n\n> 인용 quote" };
        config.cache = cache;
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::markdown_element>(luil::ui_element_id { luil::application_element_kind(1), u8"doc" }, std::move(config)), slot, scale) };
        luil::testing::raster_frame frame { static_cast<int>(slot.width), static_cast<int>(slot.height), luil::color_palette_for(luil::color_theme::dark), scale };
        frame.set_typeface(luil::configured_ui_typeface());
        frame.draw(tree, luil::interaction_snapshot {});
        return frame;
    };
    const auto different = [&](const luil::testing::raster_frame& first, const luil::testing::raster_frame& second) {
        int count { 0 };
        for (int y { 0 }; y < static_cast<int>(slot.height); ++y)
            for (int x { 0 }; x < static_cast<int>(slot.width); ++x)
                count += first.pixel_at(x, y) != second.pixel_at(x, y) ? 1 : 0;
        return count;
    };
    const system_font_reset reset {};
    const auto cache { std::make_shared<luil::markdown_cache>() };
    const auto plain { draw(cache) };
    set_system_font_ratio(1.0f);
    CHECK(different(draw(nullptr), plain) == 0);
    set_system_font_ratio(1.5f);
    const auto cached { draw(cache) };
    CHECK(different(cached, plain) > 0);
    CHECK(different(cached, draw(nullptr)) == 0);
}

TEST_CASE("A palette filled by hand without the text and line roles still draws the focus ring and links", "[ui][theme][native][raster]")
{
    constexpr float scale { 2.0f };
    constexpr luil::ui_color accent { 0xFFFF00FFu };
    luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
    palette.accent = accent;
    palette.primary_foreground = 0xFFFFFFFFu;
    palette.input_background = 0xFF000000u;
    palette.link_foreground = 0;
    palette.focus_ring = 0;
    palette.placeholder_foreground = 0;
    palette.success_accent = 0;

    const luil::ui_element_id id { luil::application_element_kind(1), u8"field" };
    const luil::rect_f slot { 20.0f * scale, 20.0f * scale, 200.0f * scale, 32.0f * scale };
    const auto draw = [&](std::unique_ptr<luil::ui_element> element, const luil::interaction_snapshot& interaction) {
        element->arrange({ slot, scale });
        const luil::ui_tree tree { std::move(element) };
        luil::testing::raster_frame frame { static_cast<int>(260.0f * scale), static_cast<int>(80.0f * scale), palette, scale };
        frame.set_typeface(luil::configured_ui_typeface());
        frame.draw(tree, interaction);
        return frame;
    };

    // 키보드 초점 테. 테는 요소의 바깥에 선다.
    luil::interaction_snapshot ring {};
    ring.focused = id;
    ring.focus_visible = true;
    const luil::rect_f around { slot.x - 10.0f, slot.y - 10.0f, slot.width + 20.0f, slot.height + 20.0f };
    CHECK(draw(std::make_unique<luil::text_button_element>(id, luil::text_button_config { .text = u8"단추" }), ring).count_color(around, accent) > 0);

    // 초점을 받은 입력 칸의 테두리
    luil::interaction_snapshot editing {};
    editing.focused = id;
    editing.focused_input = id;
    CHECK(draw(std::make_unique<luil::text_input_element>(id, luil::text_input_view {}, luil::text_input_config {}), editing).count_color(slot, accent) > 0);

    // 자리 표시 글. 칸의 테두리 안쪽에 바탕이 아닌 화소가 있으면 글이 보이는 것이다.
    luil::text_input_config hinted {};
    hinted.placeholder = u8"자리 표시";
    const auto placeholder { draw(std::make_unique<luil::text_input_element>(id, luil::text_input_view {}, hinted), luil::interaction_snapshot {}) };
    const luil::rect_f inside { slot.x + 6.0f, slot.y + 6.0f, slot.width - 12.0f, slot.height - 12.0f };
    const int inner_pixels { static_cast<int>(inside.width) * static_cast<int>(inside.height) };
    CHECK(placeholder.count_color(inside, palette.input_background) < inner_pixels);

    // 링크 글자
    const luil::text_button_config link { .text = u8"링크 ■■■", .visual = luil::text_button_visual::link };
    CHECK(draw(std::make_unique<luil::text_button_element>(id, link), luil::interaction_snapshot {}).count_color(slot, accent) > 0);

    // 성공 알림 막대의 테
    luil::info_bar_config done {};
    done.owner = u8"done";
    done.title = u8"저장했다";
    done.severity = luil::ui_severity::success;
    CHECK(draw(std::make_unique<luil::info_bar_element>(std::move(done)), luil::interaction_snapshot {}).count_color(slot, accent) > 0);
}

TEST_CASE("A long markdown body with a cache is not shaped again when the tree is rebuilt", "[ui][text-layout][native][markdown][cache]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    // 전역 배치 cache(512항목)보다 많은 블록이다.
    std::u8string text {};
    for (int count { 0 }; count < 600; ++count)
    {
        const std::string number { std::to_string(count) };
        text += u8"cached paragraph " + std::u8string { number.begin(), number.end() } + u8"\n\n";
    }
    const auto build = [&text](const std::shared_ptr<luil::markdown_cache>& cache) {
        luil::markdown_config config { .text = text };
        config.cache = cache;
        luil::markdown_element markdown { { luil::application_element_kind(1), u8"long" }, std::move(config) };
        static_cast<void>(markdown.preferred_size({}, 300.0f));
        markdown.arrange({ .slot = { 0.0f, 0.0f, 300.0f, 20000.0f }, .scale = 1.0f });
    };
    const auto shaped_by = [&build](const std::shared_ptr<luil::markdown_cache>& cache) {
        const std::uint64_t before { luil::text_layout_cache_usage().misses };
        build(cache);
        return luil::text_layout_cache_usage().misses - before;
    };

    luil::clear_text_layout_cache();
    build({});
    // cache가 없으면 앞 블록이 밀려나 다시 지을 때마다 모두 다시 shape한다.
    CHECK(shaped_by({}) > 0);

    const auto cache { std::make_shared<luil::markdown_cache>() };
    build(cache);
    CHECK(shaped_by(cache) == 0);
    luil::clear_text_layout_cache();
}

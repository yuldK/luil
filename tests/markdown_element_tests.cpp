#include "luil/ui/markdown_element.h"

#include "luil/text/grapheme.h"
#include "luil/ui/app_message.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/scroll_view_element.h"
#include "luil/ui/ui_interaction.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkRect.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <string>

namespace {
    using namespace std::chrono_literals;
    const luil::text_measurer cells { [](const std::u8string_view text, float) { return static_cast<float>(luil::text::grapheme_boundaries(text).size() - 1) * 10.0f; } };
    const luil::ui_element_id owner { luil::application_element_kind(70), u8"owner" };
    const auto started { std::chrono::steady_clock::time_point { 1s } };
    struct visit_link
    {
        std::u8string destination {};
    };

    // 시험이 중간에 그만두어도 시스템 글자 크기 표를 비운다.
    struct system_font_reset
    {
        ~system_font_reset()
        {
            static_cast<void>(luil::set_system_font_sizes({}));
        }
    };

    [[nodiscard]] std::vector<float> font_table(const float ratio)
    {
        std::vector<float> sizes {};
        for (int size { 0 }; size <= 64; ++size)
            sizes.push_back(static_cast<float>(size) * ratio);
        return sizes;
    }

    class test_group final : public luil::ui_element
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
        }
        void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
        {
            draw_children(context, interaction);
        }
    };

    [[nodiscard]] std::vector<const luil::ui_element*> links_of(const luil::ui_element& markdown)
    {
        std::vector<const luil::ui_element*> links {};
        for (const auto& child : markdown.children())
            if (child->accessibility().role == luil::access_role::link)
                links.push_back(child.get());
        return links;
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> content(const std::u8string_view first_destination = u8"app:first")
    {
        luil::markdown_config config { .text = u8"[first](" + std::u8string { first_destination } + u8") and [second](https://example.test/?x=1&y=2)" };
        config.activate_link = [](const std::u8string_view destination) { return luil::make_app_action(visit_link { std::u8string { destination } }); };
        auto markdown { std::make_unique<luil::markdown_element>(luil::ui_element_id { luil::ui_element_kind::root, u8"help" }, std::move(config)) };
        markdown->arrange({ .slot = { 0.0f, 0.0f, 120.0f, 72.0f }, .measurer = &cells });
        return std::make_shared<const luil::ui_tree>(std::move(markdown));
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> page(const float scale, std::shared_ptr<const luil::ui_tree> help = content(), const bool hidden = false)
    {
        auto root { std::make_unique<test_group>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->arrange({ { 0.0f, 0.0f, 400.0f * scale, 300.0f * scale }, scale });
        // 뒤 화면에 링크와 같은 id를 둬도 툴팁의 클릭이 이 액션을 실행해서는 안 된다.
        const auto links { links_of(*help->root()) };
        auto behind { std::make_unique<test_group>(links.empty() ? help->root()->children().front()->id() : links.front()->id()) };
        behind->set_action(luil::ui_trigger::left_click, luil::make_message_action(visit_link { u8"behind" }));
        behind->arrange({ { 0.0f, 0.0f, 400.0f * scale, 300.0f * scale }, scale });
        root->add(std::move(behind));
        auto target { std::make_unique<test_group>(owner) };
        target->set_tooltip_content({ .content = std::move(help) });
        target->set_visible(hidden == false);
        target->arrange({ { 20.0f * scale, 20.0f * scale, 30.0f * scale, 10.0f * scale }, scale });
        root->add(std::move(target));
        return std::make_shared<const luil::ui_tree>(std::move(root));
    }

    void move(luil::interaction_controller& controller, const float x, const float y, const float scale, const int milliseconds)
    {
        static_cast<void>(controller.process(luil::pointer_moved_event { .x = x * scale, .y = y * scale, .time = started + std::chrono::milliseconds { milliseconds }, .scale = scale }));
    }

    [[nodiscard]] std::u8string activated(const std::vector<luil::input_action>& actions)
    {
        REQUIRE(actions.size() == 1);
        const auto* const message { std::get_if<luil::app_message>(&actions.front()) };
        REQUIRE(message != nullptr);
        REQUIRE(message->get<visit_link>() != nullptr);
        return message->get<visit_link>()->destination;
    }
}

TEST_CASE("CommonMark blocks preserve headings, lists, quotes, fences and nested inline styles", "[ui][markdown]")
{
    const auto blocks { luil::parse_markdown(u8"# Title\n\n**bold *nested*** and `code` and ~~gone~~\n\n> quote\n\n3. third\n4. fourth\n\n```cpp\nif (x < 2) {}\n```\n\n---") };
    REQUIRE(blocks.size() == 7);
    REQUIRE(blocks[0].heading == 1);
    REQUIRE(blocks[0].text == u8"Title");
    REQUIRE(blocks[1].text == u8"bold nested and code and gone");
    REQUIRE(std::any_of(blocks[1].spans.begin(), blocks[1].spans.end(), [](const auto& span) { return span.bold && span.italic; }));
    REQUIRE(std::any_of(blocks[1].spans.begin(), blocks[1].spans.end(), [](const auto& span) { return span.code; }));
    REQUIRE(std::any_of(blocks[1].spans.begin(), blocks[1].spans.end(), [](const auto& span) { return span.strike; }));
    REQUIRE(blocks[2].quote);
    REQUIRE(blocks[3].text == u8"3. third");
    REQUIRE(blocks[4].text == u8"4. fourth");
    REQUIRE(blocks[5].code);
    REQUIRE(blocks[5].text == u8"if (x < 2) {}");
    REQUIRE(blocks[6].rule);
}

TEST_CASE("Markdown resolves reference links, escapes and entities while keeping HTML inert", "[ui][markdown]")
{
    const auto blocks { luil::parse_markdown(u8"[a &amp; b][ref] &copy; &#x1f600; \\*literal\\* <script>run()</script> ![alt](image.png)\n\n[ref]: https://example.test/?a=1&amp;b=2") };
    REQUIRE(blocks.size() == 1);
    REQUIRE(blocks[0].text.find(u8"a & b © 😀 *literal* <script>run()</script> alt") != std::u8string::npos);
    REQUIRE(std::any_of(blocks[0].spans.begin(), blocks[0].spans.end(), [](const auto& span) { return span.link == u8"https://example.test/?a=1&b=2"; }));
    REQUIRE(luil::parse_markdown(u8"").empty());
}

TEST_CASE("Markdown joins neighboring spans of the same style and link", "[ui][markdown]")
{
    // 문자 참조마다 글이 따로 와도 구간은 늘지 않는다.
    const auto blocks { luil::parse_markdown(u8"[a &amp; &amp; b](app:x) c &amp; d\n\n```\none\ntwo\n```") };
    REQUIRE(blocks.size() == 2);
    REQUIRE(blocks[0].text == u8"a & & b c & d");
    REQUIRE(blocks[0].spans.size() == 2);
    REQUIRE(blocks[0].spans[0].end == 7);
    REQUIRE(blocks[0].spans[0].link == u8"app:x");
    REQUIRE(blocks[0].spans[1].link.empty());
    REQUIRE(blocks[1].spans.size() == 1);
    // 주소가 같아도 다른 링크는 합치지 않는다.
    REQUIRE(luil::parse_markdown(u8"[a](app:x)[b](app:x)").front().spans.size() == 2);
}

TEST_CASE("Markdown keeps a link as text when open_url would refuse its address", "[ui][markdown]")
{
    // 빈칸·따옴표·`<`·`>`·백틱·제어 문자가 든 주소다. 꺾쇠 목적지와 문자 참조로 들어온다.
    constexpr std::array<std::u8string_view, 6> sources { u8"[t](<https://a.example/a b>)", u8"[t](https://a.example/&quot;x)", u8"[t](https://a.example/&lt;x)", u8"[t](https://a.example/&gt;x)",
        u8"[t](https://a.example/`x)", u8"[t](https://a.example/&#10;x)"
    };
    for (const std::u8string_view source : sources)
    {
        const auto blocks { luil::parse_markdown(source) };
        REQUIRE(blocks.size() == 1);
        CHECK(blocks[0].text == u8"t");
        CHECK(std::all_of(blocks[0].spans.begin(), blocks[0].spans.end(), [](const auto& span) { return span.link.empty() && span.link_id == 0; }));
    }
    // percent-encode한 주소와 다른 scheme은 그대로 링크다.
    REQUIRE(luil::parse_markdown(u8"[t](https://a.example/a%20b)").front().spans.front().link == u8"https://a.example/a%20b");
    REQUIRE(luil::parse_markdown(u8"[t](app:x)").front().spans.front().link == u8"app:x");
}

TEST_CASE("Markdown keeps a link as text when its address is over a limit", "[ui][markdown]")
{
    const auto linked = [](const std::vector<luil::markdown_block>& blocks) {
        std::u8string result {};
        for (const auto& block : blocks)
            for (const auto& span : block.spans)
                if (span.link.empty() == false)
                    result += block.text.substr(span.begin, span.end - span.begin);
        return result;
    };

    SECTION("one address")
    {
        const luil::markdown_limits limits { .max_link_bytes = 8 };
        const auto blocks { luil::parse_markdown(u8"[in](12345678) [out](123456789) [ref](x&amp;&amp;&amp;) [long](1234567&amp;&amp;)", limits) };
        REQUIRE(blocks.front().text == u8"in out ref long");
        // 상한은 문자 참조를 푼 바이트를 센다.
        REQUIRE(linked(blocks) == u8"inref");
        for (const auto& span : blocks.front().spans)
            REQUIRE((span.link.empty() == false) == (span.link_id != 0));
    }
    SECTION("the sum of addresses held by spans")
    {
        const luil::markdown_limits limits { .max_total_link_bytes = 25 };
        // 첫 링크는 10바이트를 쓴다. 둘째는 강조가 번갈아 구간이 셋이라 30바이트가 필요하므로 통째로 글이 되고,
        // 그 몫을 돌려받아 셋째는 링크다.
        const auto blocks { luil::parse_markdown(u8"[a](0123456789) [*b*c*d*](0123456789)\n\n[e](0123456789) [f](0123456789)", limits) };
        REQUIRE(blocks.size() == 2);
        REQUIRE(blocks[0].text == u8"a bcd");
        REQUIRE(linked(blocks) == u8"ae");
    }
    SECTION("a text over the size limit is not parsed")
    {
        const luil::markdown_limits limits { .max_bytes = 8 };
        REQUIRE(luil::parse_markdown(u8"**abcd**", limits).front().text == u8"abcd");
        const auto blocks { luil::parse_markdown(u8"**abcde**", limits) };
        REQUIRE(blocks.size() == 1);
        REQUIRE(blocks.front().text == u8"**abcde**");
        REQUIRE(blocks.front().spans.empty());
    }
}

TEST_CASE("Short markdown cannot multiply a long link address", "[ui][markdown]")
{
    const std::u8string address { u8"http://" + std::u8string(8000, u8'a') };
    const auto held = [](const std::u8string_view source) {
        std::size_t bytes { 0 };
        for (const auto& block : luil::parse_markdown(source))
            for (const auto& span : block.spans)
                bytes += span.link.size();
        return bytes;
    };
    constexpr std::size_t limit { luil::markdown_limits {}.max_total_link_bytes };

    // 문자 참조가 많은 링크 글은 구간 하나다.
    std::u8string entities { u8"[" };
    for (int index { 0 }; index < 20000; ++index)
        entities += u8"&amp;";
    entities += u8"](" + address + u8")";
    REQUIRE(held(entities) == address.size());

    // 강조가 번갈아 합칠 수 없는 구간도 합의 상한 안이다.
    std::u8string emphasis { u8"[" };
    for (int index { 0 }; index < 2000; ++index)
        emphasis += u8"a*b*";
    emphasis += u8"](" + address + u8")";
    REQUIRE(held(emphasis) <= limit);

    // 참조 정의 하나를 여러 번 써도 같다.
    std::u8string references { u8"[r]: " + address + u8"\n\n" };
    for (int index { 0 }; index < 2000; ++index)
        references += u8"[r] ";
    REQUIRE(held(references) <= limit);
    REQUIRE(held(references) > 0);
}

TEST_CASE("Markdown survives emphasis that opens or closes only inside a link address", "[ui][markdown]")
{
    const auto plain = [](const luil::markdown_block& block) {
        return std::ranges::all_of(block.spans, [](const auto& span) { return span.bold == false && span.italic == false && span.strike == false && span.code == false && span.link.empty(); });
    };

    SECTION("a closing mark without its opening mark")
    {
        // md4c는 주소 안의 여는 표식을 건너뛰고 닫는 사건만 낸다.
        for (const std::u8string_view source : { u8"[](*)*", u8"[](**)**", u8"[](~~)~~", u8"![](*)*", u8"> - [](*)*" })
        {
            const auto blocks { luil::parse_markdown(std::u8string { source } + u8"\n\nnext") };
            REQUIRE(blocks.empty() == false);
            CHECK(blocks.back().text == u8"next");
            CHECK(plain(blocks.back()));
        }
        const auto blocks { luil::parse_markdown(u8"**a [b](*)* c** d") };
        REQUIRE(blocks.size() == 1);
        REQUIRE(blocks[0].text == u8"a b c d");
        // 짝 없는 닫음은 바깥의 굵게를 끝내지 않는다.
        REQUIRE(std::ranges::all_of(blocks[0].spans, [&](const auto& span) { return span.bold == (span.end < blocks[0].text.size()) && span.italic == false; }));
    }
    SECTION("an opening mark without its closing mark")
    {
        // 닫히지 않은 강조와 링크는 그 블록에서 끝난다.
        const auto blocks { luil::parse_markdown(u8"*[a](*)\n\nnext\n\n- [b](x)") };
        REQUIRE(blocks.size() == 3);
        CHECK(plain(blocks[1]));
        REQUIRE(blocks[2].spans.size() == 1);
        CHECK(blocks[2].spans[0].link == u8"x");
        CHECK(blocks[2].spans[0].italic == false);
    }
}

TEST_CASE("An empty list item keeps its marker to itself", "[ui][markdown]")
{
    const auto texts = [](const std::u8string_view source) {
        std::vector<std::u8string> result {};
        for (const auto& block : luil::parse_markdown(source))
            result.push_back(block.text);
        return result;
    };
    // 빈 항목의 글머리표는 다음 문단에 붙지 않고 그 항목의 줄로 남는다.
    REQUIRE(texts(u8"- \n\nbody") == std::vector<std::u8string> { u8"• ", u8"body" });
    REQUIRE(texts(u8"- a\n-\n- b") == std::vector<std::u8string> { u8"• a", u8"• ", u8"• b" });
    REQUIRE(texts(u8"1. a\n2.\n\nbody") == std::vector<std::u8string> { u8"1. a", u8"2. ", u8"body" });
    REQUIRE(texts(u8"> -\n\nbody") == std::vector<std::u8string> { u8"• ", u8"body" });
}

TEST_CASE("Markdown measures wrapped text and exposes exact clickable link fragments", "[ui][markdown]")
{
    luil::markdown_config config { .text = u8"[abcdefgh](app:link)" };
    config.activate_link = [](std::u8string_view) { return luil::make_app_action(visit_link {}); };
    luil::markdown_element markdown { { luil::ui_element_kind::root, u8"body" }, std::move(config) };
    const auto size { *markdown.preferred_size({ .measurer = &cells }, 30.0f) };
    REQUIRE(size.height == 54.0f);
    markdown.arrange({ .slot = { 5.0f, 10.0f, 30.0f, size.height }, .measurer = &cells });
    const auto links { links_of(markdown) };
    REQUIRE(links.size() == 1);
    REQUIRE(markdown.hit_test(10.0f, 15.0f) == links.front());
    REQUIRE(markdown.hit_test(10.0f, 50.0f) == links.front());
    REQUIRE(markdown.hit_test(34.0f, 50.0f) == nullptr);
}

TEST_CASE("Markdown clips links to the painted document for both tooltips and clicks", "[ui][markdown][interaction]")
{
    for (const bool active : { false, true })
    {
        CAPTURE(active);
        auto root { std::make_unique<test_group>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->arrange({ .slot = { 0.0f, 0.0f, 180.0f, 80.0f } });
        auto behind { std::make_unique<test_group>(luil::ui_element_id { owner.kind, u8"behind" }) };
        behind->set_action(luil::ui_trigger::left_click, luil::make_message_action(visit_link { u8"behind" }));
        behind->arrange({ .slot = { 0.0f, 24.0f, 180.0f, 32.0f } });
        root->add(std::move(behind));

        luil::markdown_config config { .text = u8"Title\n\n[Link](app:link)" };
        if (active)
            config.activate_link = [](std::u8string_view) { return luil::make_app_action(visit_link { u8"link" }); };
        auto markdown { std::make_unique<luil::markdown_element>(owner, std::move(config)) };
        // 링크는 두 번째 문단이다. 윗부분만 남겼을 때 그 부분은 계속 맞힌다.
        markdown->arrange({ .slot = { 0.0f, 0.0f, 180.0f, 32.0f }, .measurer = &cells });
        const auto links { links_of(*markdown) };
        REQUIRE(links.size() == 1);
        REQUIRE(markdown->hit_test(5.0f, 28.0f) == links.front());
        REQUIRE(links.front()->bounds().contains(5.0f, 34.0f));
        REQUIRE(markdown->hit_test(5.0f, 34.0f) == nullptr);

        markdown->arrange({ .slot = { 0.0f, 0.0f, 180.0f, 18.0f }, .measurer = &cells });
        root->add(std::move(markdown));
        const auto tree { std::make_shared<const luil::ui_tree>(std::move(root)) };
        REQUIRE_FALSE(tree->visible_bounds(*links.front()).has_value());
        luil::interaction_controller controller {};
        controller.set_tree(tree);
        move(controller, 5.0f, 34.0f, 1.0f, 0);
        static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 5.0f, .y = 34.0f, .time = started + 10ms }));
        const auto actions { controller.process(luil::pointer_released_event { .x = 5.0f, .y = 34.0f, .time = started + 20ms }) };
        REQUIRE(activated(actions) == u8"behind");
    }
}

TEST_CASE("Markdown skips a link clipped out of its document but keeps one outside the scroll viewport", "[ui][markdown][focus]")
{
    const auto page_with_link = [](const float height, const float viewport) {
        luil::markdown_config config { .text = u8"Title\n\n[Link](app:link)" };
        config.activate_link = [](std::u8string_view) { return luil::make_app_action(visit_link { u8"link" }); };
        auto view { std::make_unique<luil::scroll_view_element>(luil::ui_element_id { luil::ui_element_kind::root }, luil::scroll_view_config { height }) };
        view->set_scroll_source(luil::scroll_source { .scroll = [](float) { return luil::make_app_action(visit_link { u8"scroll" }); } });
        view->set_content(std::make_unique<luil::markdown_element>(owner, std::move(config)));
        view->arrange({ .slot = { 0.0f, 0.0f, 180.0f, viewport }, .measurer = &cells });
        return std::make_shared<const luil::ui_tree>(std::move(view));
    };
    luil::interaction_controller controller {};
    const auto press = [&](const luil::key_code key) { return controller.process(luil::key_pressed_event { .key = key }); };
    const auto partial { page_with_link(32.0f, 32.0f) };
    controller.set_tree(partial);
    static_cast<void>(press(luil::key_code::tab));
    const auto link { controller.snapshot().focused };
    REQUIRE(link != luil::ui_element_id {});
    REQUIRE(activated(press(luil::key_code::enter)) == u8"link");

    // 같은 id가 남아도 문서 끝이 링크 첫 줄의 위쪽 변에 닿으면 이미 잡은 초점도 거둔다.
    const auto clipped { page_with_link(26.0f, 26.0f) };
    controller.set_tree(clipped);
    CHECK(controller.snapshot().focused == luil::ui_element_id {});
    CHECK(press(luil::key_code::enter).empty());
    CHECK(clipped->focus_order().empty());
    static_cast<void>(press(luil::key_code::tab));
    CHECK(controller.snapshot().focused == luil::ui_element_id {});
    static_cast<void>(controller.process(luil::access_focus_event { link }));
    CHECK(controller.snapshot().focused == luil::ui_element_id {});
    CHECK(press(luil::key_code::space).empty());

    // 문서 안의 링크가 창 밖으로 밀린 경우에는 Tab으로 찾아 창 안에 들일 수 있다.
    const auto scrollable { page_with_link(64.0f, 18.0f) };
    controller.set_tree(scrollable);
    static_cast<void>(press(luil::key_code::tab));
    REQUIRE(controller.snapshot().focused == link);
    REQUIRE_FALSE(scrollable->visible_bounds(*scrollable->find(link)).has_value());
    CHECK(activated(luil::route_reveal(*scrollable, link)) == u8"scroll");
}

TEST_CASE("A shown tooltip survives its gap and accepts links at every DPI without clicking the page", "[ui][tooltip][markdown][interaction]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        const auto tree { page(scale) };
        luil::interaction_controller controller {};
        controller.set_tree(tree);
        // 상자는 hover가 시작된 (25,25)의 커서 그림 아래 (25,45)에 서고, 내용은 여백 8을 둔 (33,53)부터다.
        move(controller, 25.0f, 25.0f, scale, 0);
        move(controller, 25.0f, 31.0f, scale, 501);
        REQUIRE(controller.snapshot().tooltip.has_value());
        REQUIRE(controller.snapshot().hovered == owner);
        // 대상 아래 끝(30)과 상자 위 끝(45) 사이를 건너는 동안 닫히지 않는다.
        move(controller, 30.0f, 44.0f, scale, 502);
        REQUIRE(controller.snapshot().tooltip.has_value());
        move(controller, 40.0f, 60.0f, scale, 503);
        const auto link { controller.snapshot().tooltip->hovered };
        REQUIRE(link.owner == u8"help/link/0:app:first");
        REQUIRE(tree->cursor_at(40.0f * scale, 60.0f * scale, controller.snapshot()) == luil::ui_cursor::hand);
        REQUIRE(controller.process(luil::pointer_pressed_event { .x = 40.0f * scale, .y = 60.0f * scale, .time = started + 504ms, .scale = scale }).empty());
        REQUIRE(controller.snapshot().pressed == luil::ui_element_id {});
        controller.set_tree(tree);
        const auto actions { controller.process(luil::pointer_released_event { .x = 40.0f * scale, .y = 60.0f * scale, .time = started + 505ms }) };
        REQUIRE(activated(actions) == u8"app:first");
        REQUIRE(controller.snapshot().tooltip.has_value());
        REQUIRE(controller.snapshot().tooltip->pressed == luil::ui_element_id {});
        move(controller, 300.0f, 200.0f, scale, 506);
        REQUIRE_FALSE(controller.snapshot().tooltip.has_value());
    }
}

TEST_CASE("Tooltip dismissal and changed content cancel pressed links", "[ui][tooltip][interaction]")
{
    const auto tree { page(1.0f) };
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    const auto enter = [&] {
        move(controller, 25.0f, 25.0f, 1.0f, 0);
        move(controller, 40.0f, 60.0f, 1.0f, 501);
        REQUIRE(controller.snapshot().tooltip.has_value());
    };
    enter();
    SECTION("Escape")
    {
        REQUIRE(controller.process(luil::key_pressed_event { .key = luil::key_code::escape, .time = started + 502ms }).empty());
        REQUIRE_FALSE(controller.snapshot().tooltip.has_value());
        REQUIRE_FALSE(controller.snapshot().hover_started_at.has_value());
    }
    SECTION("pointer leave")
    {
        static_cast<void>(controller.process(luil::pointer_left_event {}));
        REQUIRE_FALSE(controller.snapshot().tooltip.has_value());
    }
    SECTION("focus loss")
    {
        static_cast<void>(controller.process(luil::surface_focus_lost_event {}));
        REQUIRE_FALSE(controller.snapshot().tooltip.has_value());
    }
    SECTION("content replacement")
    {
        static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 40.0f, .y = 60.0f, .time = started + 502ms }));
        controller.set_tree(page(1.0f, content(u8"app:changed")));
        REQUIRE(controller.process(luil::pointer_released_event { .x = 40.0f, .y = 60.0f, .time = started + 503ms }).empty());
    }
    SECTION("same link in a newly published tree")
    {
        static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 40.0f, .y = 60.0f, .time = started + 502ms }));
        controller.set_tree(page(1.0f));
        REQUIRE(activated(controller.process(luil::pointer_released_event { .x = 40.0f, .y = 60.0f, .time = started + 503ms })) == u8"app:first");
    }
    SECTION("hidden owner")
    {
        controller.set_tree(page(1.0f, content(), true));
        REQUIRE_FALSE(controller.snapshot().tooltip.has_value());
    }
    SECTION("lost input")
    {
        static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 40.0f, .y = 60.0f, .time = started + 502ms }));
        static_cast<void>(controller.cancel_dropped_gestures());
        REQUIRE(controller.process(luil::pointer_released_event { .x = 40.0f, .y = 60.0f, .time = started + 503ms }).empty());
        REQUIRE_FALSE(controller.snapshot().tooltip.has_value());
    }
    SECTION("cancelled press")
    {
        static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 40.0f, .y = 60.0f, .time = started + 502ms }));
        REQUIRE(controller.process(luil::pointer_released_event { .cancelled = true }).empty());
    }
    SECTION("another button's press cancelled")
    {
        // 플랫폼은 쥔 단추마다 취소된 뗌을 보낸다. 다른 단추의 것은 왼쪽 누름을 거두지 않는다.
        static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 40.0f, .y = 60.0f, .time = started + 502ms }));
        REQUIRE(controller.process(luil::pointer_released_event { .x = -10000.0f, .y = -10000.0f, .button = luil::pointer_button::middle, .time = started + 503ms, .cancelled = true }).empty());
        REQUIRE(activated(controller.process(luil::pointer_released_event { .x = 40.0f, .y = 60.0f, .time = started + 504ms })) == u8"app:first");
    }
    auto snapshot { controller.snapshot() };
    REQUIRE_FALSE(luil::interaction_for_surface(std::move(snapshot), u8"other-window").tooltip.has_value());
}

TEST_CASE("Inline emphasis keeps one anchor across all of its styled fragments", "[ui][markdown]")
{
    luil::markdown_config config { .text = u8"[**bold** and *italic*](app:one) [next](app:two)" };
    config.activate_link = [](std::u8string_view) { return luil::make_app_action(visit_link {}); };
    luil::markdown_element markdown { { luil::ui_element_kind::root, u8"styled" }, std::move(config) };
    markdown.arrange({ .slot = { 0.0f, 0.0f, 300.0f, 100.0f }, .measurer = &cells });
    const auto links { links_of(markdown) };
    REQUIRE(links.size() == 2);
    REQUIRE(links[0]->accessibility().name == u8"bold and italic");
    REQUIRE(markdown.hit_test(10.0f, 5.0f) == links[0]);
    REQUIRE(markdown.hit_test(100.0f, 5.0f) == links[0]);
}

TEST_CASE("Markdown stands in the access tree as one part per block with heading levels", "[ui][markdown][access]")
{
    using luil::access_role;
    const auto make = [](const std::u8string_view text) {
        return std::make_unique<luil::markdown_element>(luil::ui_element_id { luil::ui_element_kind::root, u8"doc" }, luil::markdown_config { .text = std::u8string { text } });
    };
    const auto publish = [](std::unique_ptr<luil::markdown_element> markdown) {
        markdown->arrange({ .slot = { 5.0f, 10.0f, 400.0f, 400.0f }, .measurer = &cells });
        return luil::ui_tree { std::move(markdown) };
    };
    const std::u8string_view text { u8"# Title\n\nsee [docs](https://a.b) and [more](https://c.d)\n\n---\n\n### Part [x](https://e.f)\n\n- item\n\n```\ncode\n```" };

    SECTION("parts follow the document order and links follow their block")
    {
        const luil::ui_tree tree { publish(make(text)) };
        const luil::access_snapshot snapshot { luil::make_access_snapshot(tree) };
        struct expected_part
        {
            access_role role { access_role::none };
            std::u8string_view name {};
            int level { 0 };
            std::u8string_view value {};
        };
        const std::vector<expected_part> expected {
            { access_role::group },
            { access_role::heading, u8"Title", 1 },
            { access_role::static_text, u8"see docs and more" },
            { access_role::link, u8"docs", 0, u8"https://a.b" },
            { access_role::link, u8"more", 0, u8"https://c.d" },
            { access_role::separator },
            { access_role::heading, u8"Part x", 3 },
            { access_role::link, u8"x", 0, u8"https://e.f" },
            { access_role::static_text, u8"• item" },
            { access_role::static_text, u8"code" },
        };
        REQUIRE(snapshot.entries.size() == expected.size());
        for (std::size_t index { 0 }; index < expected.size(); ++index)
        {
            CAPTURE(index);
            const luil::access_snapshot_entry& entry { snapshot.entries[index] };
            REQUIRE(entry.info.role == expected[index].role);
            REQUIRE(entry.info.name == expected[index].name);
            REQUIRE(entry.info.value == expected[index].value);
            REQUIRE(luil::access_heading_level(entry.info) == expected[index].level);
            REQUIRE(entry.parent == (index == 0 ? luil::ui_element_id {} : tree.root()->id()));
        }
    }
    SECTION("a point answers its block and the parts take no press")
    {
        const luil::ui_tree tree { publish(make(text)) };
        const auto parts { luil::access_children(*tree.root()) };
        // 제목은 첫 줄, 문단은 그 아래다. 조각은 slot의 원점을 더한 자리에 선다.
        REQUIRE(parts[0]->bounds().x == 5.0f);
        REQUIRE(parts[0]->bounds().y == 10.0f);
        REQUIRE(parts[1]->bounds().y > parts[0]->bounds().y + parts[0]->bounds().height);
        REQUIRE(luil::access_element_at(tree, 10.0f, 15.0f) == parts[0]);
        const float line { parts[1]->bounds().y + 4.0f };
        REQUIRE(luil::access_element_at(tree, 10.0f, line) == parts[1]);
        // 링크는 조각 위에 선다 ("see " 뒤의 첫 글자).
        REQUIRE(luil::access_element_at(tree, 50.0f, line) == parts[2]);
        REQUIRE(tree.hit_test(10.0f, 15.0f) == nullptr);
    }
    SECTION("an application name goes to the group")
    {
        auto markdown { make(u8"text") };
        markdown->set_access_name(u8"Release notes");
        REQUIRE(markdown->accessibility() == luil::access_info { .role = access_role::group, .name = u8"Release notes" });
    }
    SECTION("a leaf reads the whole document as one text")
    {
        auto markdown { make(u8"# Title\n\n[docs](https://a.b)") };
        markdown->set_access_leaf(true);
        const luil::access_snapshot snapshot { luil::make_access_snapshot(publish(std::move(markdown))) };
        REQUIRE(snapshot.entries.size() == 1);
        REQUIRE(snapshot.entries[0].info == luil::access_info { .role = access_role::static_text, .name = u8"Title\ndocs" });
    }
    SECTION("a growing live document announces only the block that changed")
    {
        const auto live = [&](const std::u8string_view source) {
            auto markdown { make(source) };
            markdown->set_live_region(luil::access_live::polite);
            return luil::make_access_snapshot(publish(std::move(markdown)));
        };
        const auto announced = [&](const std::u8string_view before, const std::u8string_view after) {
            std::vector<std::u8string> result {};
            for (const luil::access_change& change : luil::diff_access_snapshots(live(before), live(after)))
                if (change.kind == luil::access_change_kind::live_region)
                    result.push_back(change.id.owner);
            return result;
        };
        using owners = std::vector<std::u8string>;
        REQUIRE(announced(u8"# Title\n\nfirst", u8"# Title\n\nfirst words") == owners { u8"doc/block/1" });
        // 새 링크의 글은 블록의 글에 있다. 링크도 문서 묶음도 따로 알리지 않는다.
        REQUIRE(announced(u8"see", u8"see [docs](app:x)") == owners { u8"doc/block/0" });
        REQUIRE(announced(u8"[a](app:a)", u8"[a](app:a)\n\n[b](app:b)") == owners { u8"doc/block/1" });
        // 앞에 블록이 끼면 뒤 조각의 번호가 밀린다. 글이 그대로인 조각은 알리지 않는다.
        REQUIRE(announced(u8"one\n\n[two](app:2)\n\nthree", u8"zero\n\none\n\n[two](app:2)\n\nthree") == owners { u8"doc/block/0" });
        REQUIRE(announced(u8"one\n\ntwo", u8"zero\n\none\n\ntwo more") == owners { u8"doc/block/0", u8"doc/block/2" });
        // 블록이 빠지면 새로 읽을 글이 없다.
        REQUIRE(announced(u8"one\n\ntwo\n\nthree", u8"two\n\nthree").empty());
        REQUIRE(announced(u8"one\n\ntwo", u8"one").empty());
        REQUIRE(announced(u8"one\n\ntwo", u8"two\n\none").empty());
        // 같은 글의 블록이 하나 더 서면 그것은 옮겨 온 것이 아니다.
        REQUIRE(announced(u8"same", u8"same\n\nsame") == owners { u8"doc/block/1" });
    }
    SECTION("a live region around the document still speaks for every change in it")
    {
        const auto inside = [&](const std::u8string_view source) {
            auto pane { std::make_unique<test_group>(luil::ui_element_id { luil::ui_element_kind::root, u8"pane" }) };
            pane->set_access_role(access_role::pane);
            pane->set_live_region(luil::access_live::polite);
            pane->arrange({ .slot = { 0.0f, 0.0f, 400.0f, 400.0f } });
            auto markdown { make(source) };
            markdown->arrange({ .slot = { 0.0f, 0.0f, 400.0f, 400.0f }, .measurer = &cells });
            pane->add(std::move(markdown));
            return luil::make_access_snapshot(luil::ui_tree { std::move(pane) });
        };
        for (const std::u8string_view after : { u8"one\n\ntwo more", u8"two", u8"one" })
        {
            const auto changes { luil::diff_access_snapshots(inside(u8"one\n\ntwo"), inside(after)) };
            REQUIRE(changes.back().kind == luil::access_change_kind::live_region);
            REQUIRE(changes.back().id.owner == u8"pane");
        }
    }
}

TEST_CASE("Markdown draws only the blocks that touch the clip", "[ui][markdown]")
{
    std::u8string text {};
    for (int index { 0 }; index < 100; ++index)
        text += u8"```\ncode\n```\n\n";
    luil::markdown_element markdown { { luil::ui_element_kind::root, u8"long" }, { .text = text } };
    const auto size { *markdown.preferred_size({ .measurer = &cells }, 300.0f) };
    markdown.arrange({ .slot = { 0.0f, 0.0f, 300.0f, size.height }, .measurer = &cells });
    const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
    // 코드 블록은 저마다 바탕을 그리므로 그린 명령의 수가 블록의 수를 따른다.
    const auto drawn = [&](const SkRect& clip) {
        SkPictureRecorder recorder {};
        SkCanvas* const canvas { recorder.beginRecording(SkRect::MakeWH(300.0f, size.height)) };
        canvas->clipRect(clip);
        luil::draw_context context { .canvas = *canvas, .palette = palette };
        markdown.draw(context, {});
        return recorder.finishRecordingAsPicture()->approximateOpCount();
    };
    const int whole { drawn(SkRect::MakeWH(300.0f, size.height)) };
    REQUIRE(whole >= 100);
    // 가운데 한 화면만 보이면 걸친 블록과 그 이웃만 그린다.
    const float middle { size.height / 2.0f };
    const int window { drawn(SkRect::MakeLTRB(0.0f, middle, 300.0f, middle + 100.0f)) };
    REQUIRE(window > drawn(SkRect::MakeEmpty()));
    REQUIRE(window < whole / 5);
}

TEST_CASE("An oversized hover scrolls without passing wheel or clicks to the underlying page", "[ui][tooltip][markdown][interaction]")
{
    const auto help { content() };
    const auto tree { page(1.0f, help) };
    // 내용의 높이를 키워 주 표면보다 긴 툴팁을 만든다.
    auto tall { std::make_unique<test_group>(luil::ui_element_id { luil::ui_element_kind::root, u8"tall" }) };
    tall->arrange({ { 0.0f, 0.0f, 120.0f, 1000.0f }, 1.0f });
    auto bottom { std::make_unique<test_group>(luil::ui_element_id { owner.kind, u8"bottom-link" }) };
    bottom->arrange({ { 0.0f, 960.0f, 120.0f, 40.0f }, 1.0f });
    bottom->set_action(luil::ui_trigger::left_click, luil::make_message_action(visit_link { u8"bottom" }));
    tall->add(std::move(bottom));
    // page helper는 접근 자식 하나를 뒤 화면 id로 쓰므로 같은 경로를 재사용할 수 있다.
    const auto tall_tree { page(1.0f, std::make_shared<const luil::ui_tree>(std::move(tall))) };
    luil::interaction_controller controller {};
    controller.set_tree(tall_tree);
    move(controller, 25.0f, 25.0f, 1.0f, 0);
    move(controller, 35.0f, 48.0f, 1.0f, 501);
    REQUIRE(controller.snapshot().tooltip.has_value());
    REQUIRE(controller.process(luil::mouse_wheel_event { .x = 35.0f, .y = 48.0f, .delta = -12000.0f, .time = started + 502ms }).empty());
    REQUIRE(controller.snapshot().tooltip->scroll_offset == 716.0f);
    move(controller, 35.0f, 260.0f, 1.0f, 503);
    REQUIRE(controller.snapshot().tooltip->hovered.owner == u8"bottom-link");
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 35.0f, .y = 260.0f, .time = started + 504ms }));
    REQUIRE(activated(controller.process(luil::pointer_released_event { .x = 35.0f, .y = 260.0f, .time = started + 505ms })) == u8"bottom");
}

TEST_CASE("A markdown cache reuses the parsed blocks and their layouts across trees", "[ui][markdown][cache]")
{
    constexpr std::size_t paragraphs { 600 };
    std::u8string text {};
    for (std::size_t count { 0 }; count < paragraphs; ++count)
    {
        const std::string number { std::to_string(count) };
        text += u8"paragraph " + std::u8string { number.begin(), number.end() } + u8"\n\n";
    }
    int measured { 0 };
    const auto count_width = [&measured](const std::u8string_view value, float) {
        ++measured;
        return static_cast<float>(value.size()) * 5.0f;
    };
    const luil::text_measurer counting { count_width };
    const auto cache { std::make_shared<luil::markdown_cache>() };
    // tree를 새로 지을 때처럼 요소를 새로 세워 재고 배치한다.
    const auto build = [&](const std::u8string& body, const float width, const std::shared_ptr<luil::markdown_cache>& held) {
        luil::markdown_config config { .text = body };
        config.cache = held;
        luil::markdown_element markdown { owner, std::move(config) };
        static_cast<void>(markdown.preferred_size({ .measurer = &counting }, width));
        markdown.arrange({ .slot = { 0.0f, 0.0f, width, 20000.0f }, .scale = 1.0f, .measurer = &counting });
        return markdown.blocks().size();
    };

    measured = 0;
    REQUIRE(build(text, 300.0f, nullptr) == paragraphs);
    const int uncached { measured };
    measured = 0;
    build(text, 300.0f, nullptr);
    CHECK(measured == uncached);

    REQUIRE(build(text, 300.0f, cache) == paragraphs);
    CHECK(cache->parse_count() == 1);
    CHECK(cache->block_layout_count() == paragraphs);
    measured = 0;
    build(text, 300.0f, cache);
    CHECK(cache->parse_count() == 1);
    CHECK(cache->block_layout_count() == paragraphs);
    // 표본 글의 폭만 다시 잰다 (`preferred_size`와 `arrange`에 하나씩).
    CHECK(measured == 2);

    // 폭이 다르면 다시 배치하고, 두 벌까지는 번갈아 물어도 다시 배치하지 않는다.
    build(text, 200.0f, cache);
    CHECK(cache->block_layout_count() == paragraphs * 2);
    build(text, 300.0f, cache);
    build(text, 200.0f, cache);
    CHECK(cache->block_layout_count() == paragraphs * 2);
    CHECK(cache->parse_count() == 1);

    // 글이 바뀌면 해석과 배치를 다시 한다.
    CHECK(build(text + u8"tail", 300.0f, cache) == paragraphs + 1);
    CHECK(cache->parse_count() == 2);
    CHECK(cache->block_layout_count() == paragraphs * 3 + 1);
}

TEST_CASE("Markdown text and its lines follow the system text size", "[ui][markdown][font-scale]")
{
    const luil::text_measurer sized { [](const std::u8string_view value, const float size) { return static_cast<float>(value.size()) * size * 0.5f; } };
    const std::u8string text { u8"# One\n\n###### Six\n\nbody\n\n```\ncode\n```\n\n---\n\n> quote" };
    const auto element_height = [&](const float scale) {
        const luil::markdown_element markdown { owner, { .text = text } };
        return markdown.preferred_size({ .scale = scale, .measurer = &sized }, 400.0f)->height;
    };
    // 블록 조각의 높이를 문서 순서로 모은다 (논리 픽셀).
    const auto block_heights = [&](const float scale) {
        luil::markdown_element markdown { owner, { .text = text } };
        markdown.arrange({ .slot = { 0.0f, 0.0f, 400.0f * scale, 1000.0f * scale }, .scale = scale, .measurer = &sized });
        std::vector<float> heights {};
        for (const auto& child : markdown.children())
            heights.push_back(child->bounds().height / scale);
        return heights;
    };

    const system_font_reset reset {};
    for (const float scale : { 1.0f, 2.0f })
    {
        CAPTURE(scale);
        REQUIRE(luil::set_system_font_sizes({}));
        // 제목 1은 18, 제목 6은 13의 1.5배이고 코드 블록은 위아래 여백 8씩이다.
        const std::vector<float> plain { 27.0f, 19.5f, 18.0f, 34.0f, 4.0f, 18.0f };
        REQUIRE(block_heights(scale) == plain);
        REQUIRE(element_height(scale) == 120.5f + 5.0f * 8.0f);
        REQUIRE(luil::set_system_font_sizes(font_table(1.0f)));
        REQUIRE(block_heights(scale) == plain);

        REQUIRE(luil::set_system_font_sizes(font_table(1.5f)));
        // 글의 줄만 커진다. 코드 블록의 여백, 구분선, 블록 사이는 그대로다.
        CHECK(block_heights(scale) == std::vector<float> { 40.5f, 29.25f, 27.0f, 43.0f, 4.0f, 27.0f });
        CHECK(element_height(scale) == 170.75f + 5.0f * 8.0f);
    }

    // 커진 글자의 폭으로 접는다.
    const auto lines_at = [&](const float ratio) {
        REQUIRE(luil::set_system_font_sizes(font_table(ratio)));
        const luil::markdown_element markdown { owner, { .text = u8"aaaa bbbb cccc dddd" } };
        return markdown.preferred_size({ .measurer = &sized }, 120.0f)->height / (18.0f * ratio);
    };
    CHECK(lines_at(1.0f) == 1.0f);
    CHECK(lines_at(1.5f) == 2.0f);

    const auto tooltip_height = [&](const float ratio) {
        REQUIRE(luil::set_system_font_sizes(font_table(ratio)));
        return luil::make_markdown_tooltip({ .text = u8"first\n\nsecond" }).content->root()->bounds().height;
    };
    CHECK(tooltip_height(1.0f) == 44.0f);
    CHECK(tooltip_height(1.5f) == 62.0f);
}

TEST_CASE("A markdown cache lays out again when the system text size changes", "[ui][markdown][cache][font-scale]")
{
    const luil::text_measurer sized { [](const std::u8string_view value, const float size) { return static_cast<float>(value.size()) * size * 0.5f; } };
    const auto cache { std::make_shared<luil::markdown_cache>() };
    // 높이와 모든 조각·링크의 자리다.
    const auto placed = [&sized](const std::shared_ptr<luil::markdown_cache>& held) {
        luil::markdown_config config { .text = u8"# One\n\n##### Five\n\nbody with a [link](app:x) in it\n\n- item\n\n```\ncode\n```" };
        config.cache = held;
        luil::markdown_element markdown { owner, std::move(config) };
        const luil::size_f size { *markdown.preferred_size({ .measurer = &sized }, 200.0f) };
        markdown.arrange({ .slot = { 0.0f, 0.0f, 200.0f, 1000.0f }, .measurer = &sized });
        std::vector<luil::rect_f> boxes { { 0.0f, 0.0f, size.width, size.height } };
        for (const auto& child : markdown.children())
            boxes.push_back(child->bounds());
        return boxes;
    };
    const system_font_reset reset {};
    const auto plain { placed(cache) };
    REQUIRE(plain == placed(nullptr));
    const std::size_t blocks { cache->block_layout_count() };

    REQUIRE(luil::set_system_font_sizes(font_table(1.5f)));
    const auto large { placed(cache) };
    CHECK(large != plain);
    CHECK(large == placed(nullptr));
    CHECK(cache->block_layout_count() == blocks * 2);
    // 같은 배율에서는 다시 배치하지 않는다.
    CHECK(placed(cache) == large);
    CHECK(cache->block_layout_count() == blocks * 2);
    CHECK(cache->parse_count() == 1);

    // 시스템의 표는 비례하지 않을 수 있다. 본문과 줄 높이가 그대로고 한 제목의 크기만 바뀌어도 다시 배치한다.
    std::vector<float> bent { font_table(1.0f) };
    REQUIRE(luil::set_system_font_sizes(bent));
    CHECK(placed(cache) == plain);
    bent[14] = 14.5f;
    REQUIRE(luil::set_system_font_sizes(bent));
    const auto headed { placed(cache) };
    CHECK(headed != plain);
    CHECK(headed == placed(nullptr));
}

TEST_CASE("A markdown cache lets go of the layouts of a replaced text", "[ui][markdown][cache]")
{
    std::u8string text {};
    for (int count { 0 }; count < 50; ++count)
        text += u8"paragraph\n\n";
    const auto cache { std::make_shared<luil::markdown_cache>() };
    const auto build = [&cache](const std::u8string& body, const float width) {
        luil::markdown_config config { .text = body };
        config.cache = cache;
        luil::markdown_element markdown { owner, std::move(config) };
        static_cast<void>(markdown.preferred_size({ .measurer = &cells }, width));
        markdown.arrange({ .slot = { 0.0f, 0.0f, width, 20000.0f }, .scale = 1.0f, .measurer = &cells });
    };
    REQUIRE(cache->held_block_count() == 0);
    build(text, 300.0f);
    build(text, 200.0f);
    REQUIRE(cache->held_block_count() == 100);

    // 옛 글의 배치는 다시 쓰일 수 없다. 짧은 글을 한 폭으로만 보여도 옛 두 벌이 남지 않는다.
    build(u8"short", 300.0f);
    CHECK(cache->held_block_count() == 1);
    // 배치하기 전에 해석만 새로 해도 놓는다.
    luil::markdown_config next { .text = u8"next" };
    next.cache = cache;
    const luil::markdown_element parsed { owner, std::move(next) };
    CHECK(cache->held_block_count() == 0);
}

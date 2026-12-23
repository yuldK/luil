#include "luil/ui/accessibility.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/markdown_element.h"
#include "luil/ui/tab_bar_element.h"
#include "luil/ui/toast_element.h"
#include "luil/ui/ui_element.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
    // 글 한 바이트가 글자 크기의 절반 폭이다 (12px에서 6).
    const luil::text_measurer half_width { [](const std::u8string_view text, const float pixel_size) { return static_cast<float>(text.size()) * pixel_size * 0.5f; } };

    struct noop_intent
    {
    };

    // 하위 트리에서 id가 같은 첫 요소다. 없으면 nullptr다.
    [[nodiscard]] const luil::ui_element* find(const luil::ui_element& element, const luil::ui_element_id& id)
    {
        if (element.id() == id)
            return &element;
        for (const auto& child : element.children())
            if (const luil::ui_element* found { find(*child, id) }; found != nullptr)
                return found;
        return nullptr;
    }

    // 하위 트리에서 역할이 링크인 요소를 차례로 모은다.
    void collect_links(const luil::ui_element& element, std::vector<const luil::ui_element*>& links)
    {
        if (luil::access_info_of(element).role == luil::access_role::link)
            links.push_back(&element);
        for (const auto& child : element.children())
            collect_links(*child, links);
    }
}

TEST_CASE("A tab item can carry its own tooltip, read as help", "[ui][tab-bar][tooltip-fields]")
{
    luil::tab_bar_config config {};
    config.owner = u8"docs";
    config.items = {
        { .key = u8"long", .label = u8"A very long document name", .tooltip = u8"C:/work/A very long document name.md" },
        { .key = u8"plain", .label = u8"Plain" },
    };
    config.selected = u8"long";
    luil::tab_bar_element bar { std::move(config) };
    bar.arrange({ .slot = { 0.0f, 0.0f, 600.0f, 36.0f }, .measurer = &half_width });

    const luil::ui_element* tab { find(bar, { luil::ui_element_kind::tab, u8"long" }) };
    REQUIRE(tab != nullptr);
    REQUIRE(tab->tooltip() == u8"C:/work/A very long document name.md");
    const luil::access_info info { luil::access_info_of(*tab) };
    REQUIRE(info.help == u8"C:/work/A very long document name.md");
    REQUIRE(info.name == u8"A very long document name");

    const luil::ui_element* plain { find(bar, { luil::ui_element_kind::tab, u8"plain" }) };
    REQUIRE(plain != nullptr);
    REQUIRE(plain->has_tooltip() == false);
}

TEST_CASE("Info bar and toast action buttons can carry a tooltip", "[ui][info-bar][toast][tooltip-fields]")
{
    luil::info_bar_config bar_config {};
    bar_config.owner = u8"sync";
    bar_config.message = u8"Sync failed";
    bar_config.action_label = u8"Retry";
    bar_config.action = luil::make_message_action(noop_intent {});
    bar_config.action_tooltip = u8"Retry now (Ctrl+R)";
    const luil::info_bar_element bar { bar_config };
    const luil::ui_element* action { find(bar, { luil::ui_element_kind::info_bar_action, u8"sync" }) };
    REQUIRE(action != nullptr);
    REQUIRE(action->tooltip() == u8"Retry now (Ctrl+R)");
    REQUIRE(luil::access_info_of(*action).help == u8"Retry now (Ctrl+R)");
    REQUIRE(luil::access_info_of(*action).name == u8"Retry");

    bar_config.action_tooltip.clear();
    const luil::info_bar_element quiet { bar_config };
    REQUIRE(find(quiet, { luil::ui_element_kind::info_bar_action, u8"sync" })->has_tooltip() == false);

    luil::toast_config toast_config {};
    toast_config.id = u8"saved";
    toast_config.text = u8"Saved";
    toast_config.action_label = u8"Undo";
    toast_config.action = luil::make_message_action(noop_intent {});
    toast_config.action_tooltip = u8"Undo the save";
    const luil::toast_element toast { toast_config };
    const luil::ui_element* undo { find(toast, { luil::ui_element_kind::toast_action, u8"saved" }) };
    REQUIRE(undo != nullptr);
    REQUIRE(undo->tooltip() == u8"Undo the save");
    REQUIRE(luil::access_info_of(*undo).help == u8"Undo the save");

    toast_config.action_tooltip.clear();
    const luil::toast_element plain_toast { toast_config };
    REQUIRE(find(plain_toast, { luil::ui_element_kind::toast_action, u8"saved" })->has_tooltip() == false);
}

TEST_CASE("Markdown links can take a tooltip built from their destination", "[ui][markdown][tooltip-fields]")
{
    luil::markdown_config config { .text = u8"[docs](https://example.test/docs) and [skip](app:skip)" };
    config.link_tooltip = [](const std::u8string_view destination) -> std::u8string {
        if (destination.starts_with(u8"app:"))
            return {};
        return std::u8string { destination } + u8" (Ctrl+click)";
    };
    luil::markdown_element markdown { luil::ui_element_id { luil::ui_element_kind::root, u8"help" }, std::move(config) };
    markdown.arrange({ .slot = { 0.0f, 0.0f, 400.0f, 72.0f }, .measurer = &half_width });

    std::vector<const luil::ui_element*> links {};
    collect_links(markdown, links);
    REQUIRE(links.size() == 2);
    REQUIRE(links[0]->tooltip() == u8"https://example.test/docs (Ctrl+click)");
    REQUIRE(luil::access_info_of(*links[0]).help == u8"https://example.test/docs (Ctrl+click)");
    REQUIRE(luil::access_info_of(*links[0]).name == u8"docs");
    REQUIRE(luil::access_info_of(*links[0]).value == u8"https://example.test/docs");
    // 빈 글을 돌려준 링크는 주소를 감춘다. 툴팁도 값도 없다.
    REQUIRE(links[1]->has_tooltip() == false);
    REQUIRE(luil::access_info_of(*links[1]).value.empty());

    // 짓는 함수가 없으면 주소 그대로가 툴팁이자 값이다. 보이는 글이 다른 곳을 말해도 갈 곳이 보인다.
    luil::markdown_element bare { luil::ui_element_id { luil::ui_element_kind::root, u8"bare" }, { .text = u8"[https://bank.example](https://other.example/login)" } };
    bare.arrange({ .slot = { 0.0f, 0.0f, 400.0f, 72.0f }, .measurer = &half_width });
    links.clear();
    collect_links(bare, links);
    REQUIRE(links.size() == 1);
    REQUIRE(links[0]->tooltip() == u8"https://other.example/login");
    REQUIRE(luil::access_info_of(*links[0]).name == u8"https://bank.example");
    REQUIRE(luil::access_info_of(*links[0]).value == u8"https://other.example/login");
    REQUIRE(luil::access_info_of(*links[0]).help == u8"https://other.example/login");
}

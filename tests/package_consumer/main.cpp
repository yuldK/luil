#include "consumer_strings.h"
#include "luil/app/webview.h"
#include "luil/generated/codicons.h"
#include "luil/net/http_body.h"
#include "luil/net/http_client.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/glyph_element.h"
#include "luil/ui/image_decode.h"
#include "luil/ui/image_encode.h"
#include "luil/ui/markdown_element.h"

#include <nlohmann/json.hpp>

#include <windows.h>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// CMakeLists가 이 target에 `luil_match_skia_asan_layout`을 걸었다. 그 함수의 강제 include가 붙어야 이 guard가 선다.
#ifndef SkASAN_DEFINED
    #error "skia_asan_layout.h was not force-included."
#endif

int main()
{
    const HMODULE module { GetModuleHandleW(nullptr) };
    for (int id = 101; id <= 104; ++id)
    {
        const HRSRC resource { FindResourceW(module, MAKEINTRESOURCEW(id), RT_RCDATA) };
        if (resource == nullptr || SizeofResource(module, resource) == 0 || LoadResource(module, resource) == nullptr)
            return 1;
    }
    const HRSRC notice_resource { FindResourceW(module, MAKEINTRESOURCEW(104), RT_RCDATA) };
    const auto notice_data { LockResource(LoadResource(module, notice_resource)) };
    if (notice_data == nullptr)
        return 5;
    const std::string_view notice_text(static_cast<const char*>(notice_data), SizeofResource(module, notice_resource));
    if (notice_text.find("Component: luil") == std::string_view::npos || notice_text.find("Copyright (c) 2026 yuldk") == std::string_view::npos
        || notice_text.find("Permission is hereby granted, free of charge") == std::string_view::npos || notice_text.find("OUT OF OR IN CONNECTION WITH THE SOFTWARE") == std::string_view::npos)
        return 6;
    if (notice_text.find("Component: MD4C") == std::string_view::npos)
        return 10;
    const auto markdown { luil::parse_markdown(u8"**help** [link](app:help) &amp;") };
    if (markdown.size() != 1 || markdown.front().text != u8"help link &")
        return 11;
    const auto tooltip { luil::make_markdown_tooltip({ .text = u8"### Help\n\n`code`" }) };
    if (tooltip.content == nullptr || tooltip.content->root() == nullptr || tooltip.content->unarranged().empty() == false)
        return 12;
    const auto font { luil::load_codicon_typeface() };
    if (font == nullptr || font->unicharToGlyph(luil::codicons::icon_search) == 0)
        return 3;
    const luil::glyph_element icon {
        luil::ui_element_id { luil::application_element_kind(0) },
        luil::glyph_config { .glyph = luil::codicons::icon_search, .typeface = font, .description = u8"검색" },
    };
    if (icon.accessibility().name != u8"검색")
        return 4;

    // 설치본의 공개 헤더와 기능별 아카이브도 소비자가 실제로 부를 수 있어야 한다.
    constexpr std::array<std::uint8_t, 4> red { 255, 0, 0, 255 };
    const auto image { luil::make_rgba_image(1, 1, red) };
    std::u8string encode_error {};
    if (luil::encode_png(image, encode_error).empty() || luil::encode_jpeg(image, 90, encode_error).empty() || luil::encode_webp(image, 90, encode_error).empty()
        || luil::encode_webp_lossless(image, encode_error).empty())
        return 7;
    const auto bytes_of = [](const std::string_view text) { return std::span<const std::uint8_t> { reinterpret_cast<const std::uint8_t*>(text.data()), text.size() }; };
    luil::image_decode_error decode_error {};
    constexpr std::string_view svg { R"(<svg xmlns="http://www.w3.org/2000/svg" width="2" height="2"><rect width="2" height="2"/></svg>)" };
    if (luil::decode_svg_bytes(bytes_of(svg), decode_error).valid() != (LUIL_CONSUMER_SVG != 0))
        return 8;
    constexpr std::string_view lottie { R"({"v":"5.7.0","fr":10,"ip":0,"op":10,"w":4,"h":4,"layers":[]})" };
    if (luil::decode_lottie_bytes(bytes_of(lottie), decode_error).valid() != (LUIL_CONSUMER_LOTTIE != 0))
        return 9;

    // JSON 본문의 형은 nlohmann의 것이다. 설치본에 함께 든 헤더만으로 값을 읽을 수 있어야 한다.
    luil::net::http_body_parse_options json_options {};
    json_options.assume_kind = luil::net::http_body_kind::json;
    constexpr std::string_view json_text { R"({"count":3})" };
    const auto body { luil::net::decode_http_body({ json_text.begin(), json_text.end() }, {}, json_options) };
    if (body.json == nullptr || body.json->value("count", 0) != 3)
        return 13;

    luil::net::http_client_config config {};
    config.deliver = [](luil::net::http_response) {};
    std::u8string error {};
    const auto client { luil::net::http_client::create(std::move(config), error) };
    if (client == nullptr)
        return 2;

    // 설치본의 CMake 함수가 지은 문자열 표와 공개 조회도 소비자가 실제로 부를 수 있어야 한다.
    const std::array<luil::string_argument, 1> strokes { { { u8"count", std::int64_t { 3 } } } };
    const luil::string_lookup strings { luil::select_strings(consumer_strings::table, {}) };
    if (consumer_strings::format(strings, consumer_strings::key::stroke_count, strokes) != u8"획 3개")
        return 14;
    // 새 필드를 더해도 공개 구조체를 순서로 채우던 앱의 값이 다른 칸에 들어가면 안 된다.
    const luil::ui_webview view {
        u8"pane", u8"slot", u8"profile", {}, 1, u8"about:blank", 0, {}
        , [](luil::webview_event) { return luil::app_message {}; }, true
    };
    if (!view.on_event || !view.report_presentation || !view.post_origin.empty())
        return 15;
    const luil::access_info item {
        luil::access_role::button, u8"Run", {}, false, {}, {}, {}, {}, false, false
        , {}, false, false, {}, false, {}, {}, false, u8"Unavailable"
    };
    if (item.enabled || item.help != u8"Unavailable" || item.move.has_value())
        return 16;
    constexpr luil::neutral_color_palette colors {
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
        , 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
        , luil::caption_color_palette { .background = 0xFF123456u }
    };
    static_assert(colors.caption.background == 0xFF123456u && colors.placeholder_foreground == 0 && colors.success_accent == 0);
    return 0;
}

#include "macos/webview_post.h"

#include "host/webview_origin.h"

#include <nlohmann/json.hpp>

namespace luil::macos {
    std::optional<std::u8string> webview_post_script(const std::u8string_view json, const std::u8string_view post_origin)
    {
        // 출처로 읽힌 글에는 따옴표도 `\`도 없어 문자열 리터럴에 그대로 둔다.
        const std::optional<std::u8string> origin { webview_target_origin(post_origin) };
        if (origin.has_value() == false)
            return std::nullopt;
        const std::string text { json.begin(), json.end() };
        if (nlohmann::json::accept(text) == false)
            return std::nullopt;
        // ASCII만 남기면 JSON 문자열 리터럴은 그대로 JavaScript 문자열 리터럴이다.
        const nlohmann::json value = text;
        const std::string literal { value.dump(-1, ' ', true) };

        std::u8string script { u8"window.location.origin===\"" };
        script.append(*origin);
        script.append(u8"\"&&window.__luilWebViewDeliver&&window.__luilWebViewDeliver(JSON.parse(");
        script.append(literal.begin(), literal.end());
        script.append(u8"))");
        return script;
    }
}

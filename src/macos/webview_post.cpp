#include "macos/webview_post.h"

#include <nlohmann/json.hpp>

namespace luil::macos {
    std::optional<std::u8string> webview_post_script(const std::u8string_view json)
    {
        const std::string text { json.begin(), json.end() };
        if (nlohmann::json::accept(text) == false)
            return std::nullopt;
        // ASCII만 남기면 JSON 문자열 리터럴은 그대로 JavaScript 문자열 리터럴이다.
        const nlohmann::json value = text;
        const std::string literal { value.dump(-1, ' ', true) };

        std::u8string script { u8"window.__luilWebViewDeliver&&window.__luilWebViewDeliver(JSON.parse(" };
        script.append(literal.begin(), literal.end());
        script.append(u8"))");
        return script;
    }
}

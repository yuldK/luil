#include "macos/webview_post.h"

#include "host/webview_origin.h"

#include <nlohmann/json.hpp>

namespace luil::macos {
    namespace {
        // 글을 받을 문서인지 페이지 안에서 보는 식이다. 받을 출처로 읽히지 않으면 비어 있다.
        [[nodiscard]] std::optional<std::u8string> document_condition(const std::u8string_view post_origin)
        {
            // `file:` 문서의 `location.origin`은 엔진에 따라 `file://`이나 `null`이라 scheme을 본다.
            if (webview_targets_local_files(post_origin))
                return u8"window.location.protocol===\"file:\"";
            const std::optional<std::u8string> origin { webview_target_origin(post_origin) };
            if (origin.has_value() == false)
                return std::nullopt;
            // 출처로 읽힌 글에는 따옴표도 `\`도 없어 문자열 리터럴에 그대로 둔다.
            return u8"window.location.origin===\"" + *origin + u8"\"";
        }
    }

    std::optional<std::u8string> webview_post_script(const std::u8string_view json, const std::u8string_view post_origin)
    {
        const std::optional<std::u8string> condition { document_condition(post_origin) };
        if (condition.has_value() == false)
            return std::nullopt;
        // JSON에는 NUL이 그대로 들지 않는다. 문법 검사는 NUL을 글의 끝으로 읽어 그 앞만 보므로 먼저 거른다.
        if (json.find(char8_t {}) != std::u8string_view::npos)
            return std::nullopt;
        const std::string text { json.begin(), json.end() };
        if (nlohmann::json::accept(text) == false)
            return std::nullopt;
        // ASCII만 남기면 JSON 문자열 리터럴은 그대로 JavaScript 문자열 리터럴이다.
        const nlohmann::json value = text;
        const std::string literal { value.dump(-1, ' ', true) };

        std::u8string script { *condition };
        script.append(u8"&&window.__luilWebViewDeliver&&window.__luilWebViewDeliver(JSON.parse(");
        script.append(literal.begin(), literal.end());
        script.append(u8"))");
        return script;
    }
}

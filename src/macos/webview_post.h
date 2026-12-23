#pragma once

#include <optional>
#include <string>
#include <string_view>

// WKWebView로 보내는 글을 JavaScript로 적는 자리다. macOS와 iOS의 웹뷰 host가 쓴다. WebKit을 모르는 층이라 core test로 돈다.
namespace luil::macos {
    // 앱의 `ui_webview::post_message`를 페이지의 다리에 건네는 script다. JSON 한 값(RFC 8259)이 아니면 비어 있고 보내지 않는다
    // (WebView2의 `PostWebMessageAsJson`과 같다).
    //  - 값으로 넘기는 길(`callAsyncJavaScript`의 arguments)도 있지만, 검사와 적기를 WebKit 없이 시험하려고 script로 돌린다.
    //    받은 글을 식으로 끼워 넣으면 JSON이 아닌 글이 페이지에서 실행되므로, ASCII 문자열 리터럴로 적어 `JSON.parse`에 넘긴다.
    [[nodiscard]] std::optional<std::u8string> webview_post_script(std::u8string_view json);
}

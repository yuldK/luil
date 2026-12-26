#pragma once

#include <optional>
#include <string>
#include <string_view>

// WKWebView로 보내는 글을 JavaScript로 적는 자리다. macOS와 iOS의 웹뷰 host가 쓴다. WebKit을 모르는 층이라 core test로 돈다.
namespace luil::macos {
    // 앱의 `ui_webview::post_message`를 페이지의 다리에 건네는 script다. JSON 한 값(RFC 8259)이 아니거나 `post_origin`
    // (`ui_webview::post_origin`)이 출처도 `file://`도 아니면 비어 있고 보내지 않는다. `post_origin`을 주지 않으면 늘 비어 있다.
    //  - **출처는 script가 도는 문서에서 견준다.** `WKWebView.URL`은 아직 서지 않은 항해의 주소일 수 있어, 그것을 보고 보내면
    //    앞 문서가 받는다. `window.location`은 페이지가 바꿔치기할 수 없고, 견주기와 건네기가 한 script라 사이에 문서가
    //    바뀌지 않는다. `file://`이면 출처 대신 `location.protocol`이 `file:`인지 본다 (`webview_targets_local_files`).
    //  - 값으로 넘기는 길(`callAsyncJavaScript`의 arguments)도 있지만, 검사와 적기를 WebKit 없이 시험하려고 script로 돌린다.
    //    받은 글을 식으로 끼워 넣으면 JSON이 아닌 글이 페이지에서 실행되므로, ASCII 문자열 리터럴로 적어 `JSON.parse`에 넘긴다.
    //  - **문서의 출처(또는 `file:`)가 맞지 않으면 script는 거짓으로 끝난다.** host가 그 답을 보고 `origin mismatch`로 알리므로
    //    조건을 고칠 때도 거짓을 지킨다. 글을 건넨 때, 문서에 다리가 없는 때, 평가가 실패한 때의 답은 거짓이 아니라 알림이 없다.
    [[nodiscard]] std::optional<std::u8string> webview_post_script(std::u8string_view json, std::u8string_view post_origin = {});
}

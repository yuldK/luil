#pragma once

#include <optional>
#include <string>
#include <string_view>

// 앱이 페이지로 보내는 글을 어느 문서에 건넬지 정하는 규칙이다 (`ui_webview::post_origin`).
//  - 플랫폼을 모르는 층이다. 모든 웹뷰 host가 같은 규칙을 쓰고 core test가 잠근다.
namespace luil {
    // 앱이 적은 받을 출처를 견줄 꼴로 적는다. 출처가 아니면 비어 있다.
    //  - `http`·`https`의 `scheme://host[:port]`만 출처다. 끝의 `/` 하나는 받는다.
    //  - scheme과 host는 소문자로, 그 scheme의 기본 port(80, 443)는 빼고 적는다. 브라우저의 `location.origin`과 같은 꼴이다.
    //  - userinfo·경로·질의·조각·공백·ASCII 밖의 글자·`*`·`null`이 있으면 출처가 아니다. 경로를 버리고 받으면
    //    앱은 그 경로만 받는다고 읽는다. 국제화 도메인은 punycode(`xn--`)로, IPv6 주소는 브라우저가 적는 줄인 꼴로 적는다.
    [[nodiscard]] std::optional<std::u8string> webview_target_origin(std::u8string_view origin);

    // 문서 주소의 출처를 같은 꼴로 적는다. `http`·`https`가 아니거나 authority를 읽지 못하면 비어 있다.
    //  - `about:`·`data:`·`blob:`·`file:` 문서에는 견줄 출처가 없다. `file:` 문서는 `webview_targets_local_files`로 가른다.
    //  - **자르지 않은 주소를 준다.** 잘린 authority는 다른 host로 읽힐 수 있다 (`bound_webview_url`).
    [[nodiscard]] std::optional<std::u8string> webview_document_origin(std::u8string_view url);

    // 앱이 적은 값이 로컬 파일 문서를 가리키는가. `file://` 하나뿐이고, scheme의 대소문자와 끝의 `/` 하나는 가리지 않는다.
    //  - `file:` 문서끼리는 견줄 출처가 없어 이 값은 모든 `file:` 문서와 맞는다 (서버의 공유 폴더에서 연 문서도 든다).
    //    그래서 host나 경로를 붙인 값은 받지 않는다. 받으면 앱은 그 폴더의 문서만 받는다고 읽는다.
    [[nodiscard]] bool webview_targets_local_files(std::u8string_view post_origin) noexcept;

    // 페이지로 보낼 글 하나에 내린 판정이다.
    enum class webview_post_verdict
    {
        send,
        // 받을 출처를 적지 않았다.
        no_target_origin,
        // 적은 것이 출처도 `file://`도 아니다.
        invalid_target_origin,
        // 주 문서가 새 문서로 옮겨 가는 중이다. 어느 문서가 받을지 정할 수 없다.
        navigation_in_progress,
        // 지금 문서의 출처가 다르다. `file://`을 적었는데 `file:` 문서가 아닌 것도 든다.
        origin_mismatch,
        // 보내려는 글이 JSON이 아니다. 글은 host가 보낼 때 읽으므로 `judge_webview_post`는 이 값을 돌려주지 않는다.
        invalid_message,
    };

    // `post_origin`은 앱이 적은 값이고 `document_url`은 지금 주 문서의 주소다.
    [[nodiscard]] webview_post_verdict judge_webview_post(std::u8string_view post_origin, std::u8string_view document_url, bool navigating);

    // 버린 까닭이다 (`webview_event::error`). `send`면 비어 있다.
    [[nodiscard]] std::u8string_view webview_post_drop_reason(webview_post_verdict verdict) noexcept;
}

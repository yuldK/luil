#pragma once

#include "luil/app/webview.h"

#include <span>
#include <string>
#include <string_view>

// 웹뷰가 어느 주소를 열고 새 창 요청을 어떻게 다룰지 정하는 규칙이다 (`webview_policy`).
//  - 플랫폼을 모르는 층이다. core test가 잠근다. host는 브라우저의 콜백에서 값을 꺼내 여기에 묻고, 답대로 막거나 연다.
//  - 페이지가 갈 수 있는 곳을 정하는 신뢰 경계라 host마다 따로 쓰지 않는다.
namespace luil {
    // 그 스킴을 여는가. `scheme`은 콜론 없는 스킴이고 대소문자를 가리지 않는다. 비어 있으면 거짓이다.
    //  - 목록(`webview_policy::allowed_schemes`)이 비어 있으면 `https`만이다.
    //  - `javascript`는 목록에 있어도 열지 않는다 — 여는 것이 아니라 실행하는 것이다.
    //  - 목록의 항목은 적힌 그대로 견준다. 소문자로 적지 않은 항목은 아무것도 열지 않는다.
    [[nodiscard]] bool webview_scheme_allowed(std::u8string_view scheme, std::span<const std::u8string> allowed);

    // 주소의 첫 `:` 앞을 스킴으로 읽어 `webview_scheme_allowed`에 묻는다. `:`가 없으면 거짓이다.
    //  - 앞의 빈칸이나 사이의 제어 문자를 걸러 읽지 않는다. 그런 글은 목록의 어느 스킴과도 같지 않다.
    //  - `javascript:`는 실제 네비게이션이 아니라 브라우저의 항해 이벤트가 나지 않는다. 앱이 적은 주소는 여는 자리에서
    //    이 함수로 거른다.
    [[nodiscard]] bool webview_url_allowed(std::u8string_view url, std::span<const std::u8string> allowed);

    // 새 창 요청(`window.open`·`target=_blank`) 하나에 내린 판정이다. 어느 것이든 두 번째 창은 띄우지 않는다.
    enum class webview_new_window_verdict
    {
        // 이 웹뷰가 그 주소로 간다.
        open_here,
        // 정책이 새 창을 열지 않는다 (`webview_policy::open_new_windows_here`가 거짓이다).
        not_opened,
        // 주 문서가 사용자 손짓으로 낸 요청이 아니다.
        not_main_gesture,
        // 스킴이 걸렸다.
        scheme_not_allowed,
    };

    // `from_main_document`는 요청한 frame이 주 문서인가다. 알 수 없으면 거짓을 넘긴다.
    //  - iframe이 낸 요청을 주 문서의 항해로 바꾸면 남의 origin의 iframe에게 호스트 문서를 갈아 끼울 힘을 주는 것이고,
    //    손짓 없는 `window.open`은 브라우저의 팝업 차단이 막던 것이다.
    [[nodiscard]] webview_new_window_verdict judge_webview_new_window(const webview_policy& policy, std::u8string_view url, bool from_main_document, bool user_gesture);

    // 막은 까닭이다 (`webview_event::error`). `open_here`면 비어 있다.
    [[nodiscard]] std::u8string_view webview_new_window_block_reason(webview_new_window_verdict verdict) noexcept;
}

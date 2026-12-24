# 서식 글 교환

[서식 있는 글 편집](rich-edit-design.md)의 글과 서식(`text_format`)을 다른 앱과 주고받고 파일로 남긴다. 복사하면 글과 HTML 조각을 한 클립에 넣고, 붙여넣을 때는 HTML을 걸러 허용한 서식만 받으며, HTML이 없으면 글로 물러선다. 저장도 같은 HTML 쓰기·읽기를 쓴다. 공개 형식은 [ui_events.h](../include/luil/ui/ui_events.h)의 `clipboard_data_copy_request::html`·`clipboard_data::html`과 [rich_text.h](../include/luil/ui/rich_text.h)의 `rich_text_to_html`·`rich_text_from_html`·`rich_text_copy_request`·`rich_text_paste`다. [그림 클립보드](image-clipboard-design.md)가 세운 한 클립 여러 형식 길 위에 선다.

## 문제

- 칸의 복사는 고른 글만 싣는다. Ctrl+C는 4단계 텍스트 칸이 먼저 받아 `copy_focused_selection`이 `clipboard_copy_request { 고른 글 }`을 낸다([ui_interaction.cpp](../src/ui/ui_interaction.cpp) 3258행). controller는 서식을 모르고 칸의 기록은 logic thread에 있다.
- 붙여넣기도 글만이다. Ctrl+V가 낸 `clipboard_paste_request`를 UI thread가 `CF_UNICODETEXT`로 읽어 insert 편집으로 바꾼다([application_window_requests.cpp](../src/win32/application_window_requests.cpp)의 `execute_clipboard_request`, [android_app.cpp](../src/android/android_app.cpp) 1748~1758행). 서식을 실을 자리가 없다.
- 여러 형식 클립은 있지만 HTML 칸이 없다. `clipboard_data_copy_request`는 글·그림·PNG(ui_events.h 703행), `clipboard_data`는 글·그림(729행)이다. Win32는 `clipboard_data_blocks`·`read_clipboard_data`([win32_image_clipboard.cpp](../src/win32/win32_image_clipboard.cpp) 91·139행)가 이 둘을 다루고, Android는 글 칸만 넣는다(android_app.cpp 1742행).
- 거르기가 없다. 외부 HTML에는 스크립트, 바깥 자원, 문서 머리, 조건부 주석이 섞여 온다. 저장소에는 HTML 읽기가 없다(마크다운은 core의 md4c, JSON은 nlohmann이다).
- 저장 형식이 없다. 앱이 `text_format`을 파일로 남기려면 형식을 직접 정한다.

## 공개 형식

```cpp
// include/luil/ui/ui_events.h, 두 구조체 끝
// `clipboard_data_copy_request::operator==`는 `= default`가 아니라 손으로 쓴 인라인 함수라 칸을 더하면 거기에도 더한다 (`html == other.html`).
// `clipboard_data`의 `==`는 `= default`다.
struct clipboard_data_copy_request { /* text, image, png */ std::u8string html {}; };  // 조각 HTML(UTF-8). 비면 HTML 형식을 넣지 않는다
struct clipboard_data { /* text, image_format, image, image_too_large, tag, sequence */ std::u8string html {}; };  // 비면 없었거나 읽지 못했다

// include/luil/ui/rich_text.h ([서식 있는 글 편집](rich-edit-design.md)의 헤더)
struct rich_text_fragment
{
    std::u8string text {};
    text::text_format format {};
};
struct rich_text_html_limits
{
    std::size_t max_bytes { std::size_t { 16 } * 1024 * 1024 };  // 넘으면 HTML을 버리고 글로 물러선다
    std::size_t max_depth { 256 };                               // 더 깊은 요소는 서식 없이 글만 읽는다
    std::size_t max_link_bytes { std::size_t { 8 } * 1024 };     // 주소 하나의 상한. 넘는 링크는 글만 남는다
    std::size_t max_total_link_bytes { std::size_t { 4 } * 1024 * 1024 };  // 링크 구간들이 쥐는 주소의 합
};
// 글을 조각 HTML로 쓴다. 문서 머리 없이 바깥 `<span>` 하나와 `<b>`·`<i>`·`<u>`·`<code>`·`<a href>`·`<br>`만 쓴다.
[[nodiscard]] std::u8string rich_text_to_html(std::u8string_view text, const text::text_format& format);
// HTML을 걸러 읽는다. 허용 밖의 요소는 버리거나 글만 남긴다. 바깥 자원을 읽지 않는다.
[[nodiscard]] rich_text_fragment rich_text_from_html(std::u8string_view html, const rich_text_html_limits& limits = {});
// 고른 구간의 글과 HTML이다. 고른 구간이 없으면 빈 요청이다.
[[nodiscard]] clipboard_data_copy_request rich_text_copy_request(const text::text_edit_state& state);
// 클립보드 답을 caret에 넣는다. `plain`이거나 HTML이 없으면 글을 넣고, 아니면 거른 조각을 넣는다. 그림은 넣지 않는다.
bool rich_text_paste(text::text_edit_state& state, const clipboard_data& data, bool plain = false);

// include/luil/ui/text_area_element.h, `text_area_config` 끝에
// 복사·잘라내기·붙여넣기 키를 칸이 쓰지 않고 `key_handler`로 넘긴다 (서식 칸). `text_input_snapshot`에 같은 이름으로 실린다.
bool clipboard_keys_to_parent { false };

// include/luil/ui/ui_element.h, `text_input_snapshot` 끝에 (칸이 설정에서 옮겨 싣는다)
bool clipboard_keys_to_parent { false };
```

앱의 길은 이렇다. 칸에 단 `make_rich_text_key_handler`가 Ctrl+C를 `rich_text_command::copy` 앱 메시지로 낸다. logic thread가 `app_host::post_clipboard_request(rich_text_copy_request(state))`를 부른다. 잘라내기는 그 뒤에 `text_edit_erase_selection`을 부른다. 붙여넣기는 `clipboard_data_paste_request { tag }`를 넣고, `app_delegate::make_clipboard_data_message`의 답을 받은 `handle`이 `rich_text_paste`를 부른다.

## 규칙

**키 경로.**

- `clipboard_keys_to_parent`인 칸에서는 Ctrl+C·Ctrl+X·Ctrl+V(Shift 포함), Ctrl+Insert(Shift 포함), Shift+Insert, Shift+Delete가 4단계에서 소비되지 않고 8단계 `key_handler`로 간다. 이 갈래는 controller의 `process_text_input_key`에 있다. 읽기 전용 칸이 Ctrl+X·Ctrl+V를 삼키는 갈래는 그 앞이라 그대로다.
- `make_rich_text_key_handler`는 명령표와 별도로 위의 고정 조합을 `copy`·`cut`·`paste`로, Ctrl+Shift+V를 `paste_plain`으로 옮긴다. 이 조합은 사용자가 다시 정하지 않는다(편집의 표준 키다).
- Ctrl+Insert는 Shift와 상관없이 `copy`다. controller가 Insert에 Ctrl이나 Shift가 서면 칸 밖으로 넘기므로 Ctrl+Shift+Insert도 처리기에 닿고, 플래그 없는 칸의 Insert 갈래가 Ctrl을 먼저 보는 것과 같은 규칙으로 복사한다. 처리기가 버리면 그 키가 아무에게도 가지 않고 위로 흐르기만 한다.
- 플래그를 끈 칸의 복사는 평문이고, 붙여넣은 글은 넣은 글의 서식 규칙(앞 글자를 이어받음)을 따른다. 깨지는 것은 없고 서식만 빠진다.
- 암호 칸은 서식 칸이 아니다. 플래그를 세워도 칸이 `secret`이면 controller가 지금처럼 복사를 막는다.

**쓰기(복사·저장).**

- `<a href>`는 링크마다 한 번, 서식 태그는 서식이 같은 조각마다 끊어 열고 닫는다. 바깥부터 `<a href>`, `<code>`, `<b>`, `<i>`, `<u>` 차례다. 겹침을 다시 짜지 않으므로 늘 바르게 닫힌다. `<a>`를 조각마다 열면 긴 주소의 링크 안에서 서식이 자주 바뀔 때 HTML이 주소 길이에 조각 수를 곱한 크기가 된다.
- 글의 `&`·`<`·`>`, 속성의 `"`를 이스케이프하고 줄 바꿈은 `<br>`이다. CR은 `&#13;`로 써서 읽기가 글자 그대로 되돌린다(Windows 붙여넣기가 남긴 CR LF도 왕복한다). 공백 여럿과 탭은 `white-space: pre-wrap`을 건 바깥 `<span>` 하나로 지킨다. 빈 글은 빈 HTML이다.
- 왕복: `rich_text_from_html(rich_text_to_html(t, f))`는 1단계 서식에서 `{ t, f }`와 같다. 링크는 읽기가 받는 scheme이고 열 수 없는 글자가 없으며 주소 한도 안이어야 한다. 한도를 넘는 링크를 담은 글을 저장 형식으로 쓰는 앱은 읽을 때 더 큰 `rich_text_html_limits`를 준다.

**읽기(붙여넣기·불러오기).**

- 서식: `b`·`strong`은 굵게, `i`·`em`은 기울임, `u`·`ins`는 밑줄, `code`·`kbd`·`samp`·`tt`는 코드다. `style` 속성은 `font-weight`(bold, bolder, 600 이상은 켬, normal·400은 끔), `font-style`(italic, oblique), `text-decoration`·`text-decoration-line`(underline, none), `white-space`(pre, pre-wrap은 공백을 지킨다)만 읽고, 태그보다 앞선다. 문서 편집기는 굵게를 `style`로만 싣거나 감싸는 `<b>`를 `font-weight: normal`로 끄기 때문이다.
- 링크: `a`의 `href`가 `http:`·`https:`·`mailto:`(대소문자 무시, 앞뒤 공백 무시)일 때만 링크다. 다른 scheme(`javascript:`, `data:`, `file:`)과 scheme 없는 상대 주소는 링크 없이 글만 남긴다. 앞뒤 공백을 뺀 주소에 `open_url`이 열지 않는 글자(빈칸·따옴표·`<`·`>`·백틱·제어 문자)가 남아도 글만 남긴다 — 열 수 없는 주소는 링크로 세우지 않는다.
- 구조: `br`은 줄 바꿈이고 그 자리의 서식과 링크를 받는다. `p`·`div`·`li`·`h1`~`h6`·`blockquote`·`pre`·`tr`과 `ul`·`ol`·`table`·`dl`·`dt`·`dd`·`section`·`article`·`header`·`footer`는 블록이라 앞뒤에 줄 바꿈 하나를 둔다(겹치지 않고, 서식이 없고, 글이 이어질 때만 나온다). `hr`은 블록 경계다. `td`·`th` 사이는 탭이다. 블록의 모양(제목 크기, 목록 기호)은 1단계에 버린다.
- 버림: `script`·`style`·`head`·`title`·`template`·`noscript`·`svg`·`math`·`iframe`·`object`는 내용째 버린다. 내용이 글인 `script`·`style`·`title`·`iframe`·`noscript`(와 `xmp`·`noembed`·`noframes`)는 닫는 태그까지 글자 그대로 건너뛰고, 내용이 markup인 `head`·`template`·`svg`·`math`·`object`는 숨긴 채 짝을 맞춘다. `body`가 열리면 닫지 않은 `head`를 닫는다. `img`는 버린다(대체 글도 넣지 않는다). 주석, `<!doctype>`, CDATA, 처리 지시는 버린다. 그 밖의 모르는 요소는 태그만 버리고 글을 남긴다(`style`은 읽는다). 스스로 닫은 태그(`<b/>`)는 열지 않는다.
- 글: 문자 참조는 숫자 꼴과 `amp`·`lt`·`gt`·`quot`·`apos`·`nbsp`(U+00A0)를 푼다. 모르는 이름과 `;` 없는 이름은 글 그대로이고, 0·surrogate·`U+10FFFF` 밖의 숫자는 U+FFFD다. 참조가 낸 글자는 공백 접기를 받지 않는다. `pre`와 공백을 지키는 `white-space` 밖의 공백 여럿은 하나로 접고(처음 만난 공백 자리의 서식과 링크를 받는다) 줄 처음과 블록 가장자리의 공백은 버린다. 지키는 공백의 CR LF와 CR은 줄 바꿈 하나다.
- 한도: `max_bytes`를 넘거나 깨진 UTF-8이면 HTML을 버리고 `clipboard_data::text`로 물러선다. `max_depth`보다 깊은 요소는 서식 없이 글만 읽는다. 그런 요소는 스택에 올리지 않고 수만 세며(닫는 태그 하나가 하나를 지운다), 숨길 요소는 닫는 태그까지 건너뛴다. 끝나지 않은 태그·따옴표를 만나면 거기서 멈춘다. 읽기는 바깥 주소를 풀거나 가져오지 않는다.
- 링크 한도: 주소 하나가 `max_link_bytes`(8 KiB)를 넘으면 링크를 버린다. `text_format`은 링크 구간마다 주소를 쥐는데, `href` 없는 안쪽 `<a>`나 블록 경계가 한 링크를 여러 구간으로 끊을 수 있어 작은 HTML이 주소 길이에 구간 수를 곱한 메모리를 요구한다. 그래서 구간들이 쥐는 주소의 합도 `max_total_link_bytes`(4 MiB)로 묶고, 넘기는 구간은 글만 남긴다. 파서 안에서는 주소를 표에 한 번 두고 요소와 공백이 번호로 가리킨다.
- 붙여넣은 조각은 자기 서식을 그대로 가진다(`text_edit_insert_formatted`, 실행 취소 한 덩어리). 주변 서식과 섞지 않는다. 서식 없이 붙이는 길은 `paste_plain`이다.

**그림.** `clipboard_data`에 그림만 있으면 `rich_text_paste`는 거짓을 돌려주고 아무것도 넣지 않는다. 글과 그림이 함께 오면 글만 넣는다. 그림이 필요한 앱은 같은 답에서 `decode_clipboard_image`로 따로 읽는다. 인라인 그림은 1단계에 없다.

## 결정

**7. 서식 복사·붙여넣기의 길.** 칸의 플래그로 키를 `key_handler`에 넘기고, logic thread가 `clipboard_data_*` 요청을 짓는다. 서식과 기록이 logic thread에 있어 HTML도 거기서 짓는다. controller가 요청을 지으면 controller가 HTML 쓰기를 알아야 하고 붙여넣기 편집에도 서식 조각을 실어야 한다. 앱 메시지 한 단계를 거치며, 플래그를 끈 칸은 평문으로 복사한다.

**8. 교환 형식.** HTML 하나(Win32 등록 형식 "HTML Format", Android `ClipData.newHtmlText`·`getHtmlText`)와 글을 넣고 읽는다. 브라우저·문서 편집기·워드 프로세서가 모두 HTML을 넣고 읽으며, 1단계 서식은 HTML 왕복이 정확해 luil 전용 형식을 따로 둘 까닭이 없다. RTF는 쓰기·읽기와 거르기를 따로 지어야 하고 Android에 관례가 없어 `rtf` 칸을 두지 않는다. 그래서 RTF만 읽는 앱에는 평문이 붙는다.

**9. 거르기의 폭.** 허용 태그와 `style`의 서식 속성을 읽는다. 태그로 싣는 브라우저와 `style`로 싣는 문서 편집기 모두에서 굵게·기울임·밑줄이 온다. 태그만 읽으면 `font-weight: normal`로 끈 감싸는 `<b>` 때문에 글 전체가 굵게 붙는다. CSS 값 일부를 읽는 작은 파서가 들고, 읽기 규칙에 적은 속성 밖의 CSS는 읽지 않는다.

**10. 저장 형식.** 클립보드와 같은 HTML 쓰기·읽기를 쓴다. 코드가 한 벌이고 1단계 서식이 정확히 왕복하며 다른 프로그램이 연다. 마크다운은 밑줄 문법이 없고 `parse_markdown`이 HTML을 글로 표시해([markdown_element.h](../include/luil/ui/markdown_element.h)) 밑줄이 왕복하지 않는다. 사람이 원문으로 고치기에는 마크다운보다 어렵다.

**구현 결정 C. 고정 키 판정은 공개하지 않는다.** 복사·붙여넣기 키를 명령으로 옮기는 판정은 `rich_text_commands.cpp` 안의 함수이고 `make_rich_text_key_handler`가 명령표보다 먼저 부른다. 앱이 볼 것은 처리기가 내는 `copy`·`cut`·`paste`·`paste_plain` 메시지뿐이다. 판정을 공개하면 사용자가 다시 정하지 않는 키를 앱이 따로 다룰 자리가 생겨 두 칸의 키가 갈린다.

**구현 결정 D. Win32 HTML 읽기 상한.** `win32_image_clipboard.h`의 `max_clipboard_html_bytes`(16 MiB, `rich_text_html_limits::max_bytes`와 같은 값)를 넘는 조각은 UI thread에서 복사하지 않고 `html`을 비운다. 다른 프로세스가 정한 블록 크기라 상한이 없으면 붙여넣기 한 번이 UI thread에서 그만큼을 잡는다. 붙여넣기는 글로 물러선다. Android는 framework가 이미 Java 글로 들고 있어 따로 자르지 않는다.

**구현 결정 E. 데모의 클립보드 요청.** 견본(`examples/demo/rich_text_sample.h`)이 복사·붙여넣기 명령을 받으면 요청(`clipboard_data_copy_request`나 표식 단 `clipboard_data_paste_request`)을 지어 쥐고, host를 쥔 셸이 같은 logic turn에 `take_clipboard_request`로 가져가 넣는다. 붙여넣기 답은 셸의 `make_clipboard_data_message`가 표식(`rich_text_clipboard_tag`)으로 갈라 `rich_text_clipboard_intent`로 짓는다. 모바일 driver는 host를 몰라 delegate가 `on_started`에서 `clipboard_host_intent { &host }`를 한 번 보낸다(데스크톱 셸이 `host_`를 쥐는 것과 같은 수명). 앱 UI 명령의 인자에 HTML을 실으면 잘라내기가 두 메시지로 갈리고 글을 HTML에서 다시 꺼내야 한다.

## 플랫폼

**Win32.** `win32_image_clipboard.cpp`의 `clipboard_data_blocks`가 `html`이 있으면 "HTML Format" 블록을 `CF_UNICODETEXT` 앞에 더한다. 넣는 차례는 "PNG", `CF_DIBV5`, "HTML Format", `CF_UNICODETEXT`이고 하나라도 실패하면 거두는 `put_clipboard_blocks` 규칙이 그대로다. 블록은 `Version:0.9`와 `StartHTML`·`EndHTML`·`StartFragment`·`EndFragment` 머리(열 자리 0 채움이라 머리 길이가 값과 상관없다, UTF-8 바이트 offset) 뒤에 `<html><body>`와 `<!--StartFragment-->`·`<!--EndFragment-->` 주석으로 감싼 조각이고, 끝에 NUL 한 바이트를 붙인다(`EndHTML`은 그 앞). `read_clipboard_data`는 같은 한 번 열기 안에서 그 형식을 읽어 머리의 조각 offset을 `GlobalSize` 범위(첫 NUL까지) 안에서 확인하고, 조각 offset이 없거나 맞지 않으면 `StartHTML`~`EndHTML`을 쓴다(`EndHTML:-1`은 블록 끝). 머리는 CRLF·LF 줄을 모두 읽고 `SourceURL` 같은 모르는 키는 넘긴다. 둘 다 맞지 않거나 깨진 UTF-8이면 `html`을 비운다. 머리 짓기와 풀기는 순수 함수(`cf_html_block`, `cf_html_fragment`)로 두어 test가 직접 본다.

**Android.** Java 소스는 0줄이다. `android_clipboard.cpp`가 `ClipData.newHtmlText(label, text, html)`(API 16) 정적 메서드를 JNI로 불러 글과 HTML을 한 항목에 넣는 `copy_rich_text_to_clipboard`를 두고(HTML이 비면 `copy_text_to_clipboard`), 읽기(`read_clipboard_data`)는 글을 집은 그 항목의 `getHtmlText()`를 함께 부른다. 둘 다 기존 framework 클래스를 부르는 것이라 Java 클래스를 쓰지 않는다. `android_app.cpp`의 `clipboard_data_copy_request` 분기가 이 함수를 불러 여러 형식 복사도 글과 HTML을 한 항목에 넣는다(글이 비면 넣지 않는다). 터치 편집 메뉴의 복사·붙여넣기는 평문 그대로다. 메뉴의 실행(`android_app.cpp` 1290행 `execute_edit_menu`)이 controller를 거치지 않고 고른 글을 `copy_text_to_clipboard`로 넣고 붙여넣기를 `clipboard_paste_request`로 바로 실행하므로 칸의 플래그가 닿지 않는다. unsupported로 둘 부분은 없다.

## 다른 기능과의 관계

- **controller.** `process_text_input_key`는 snapshot의 `clipboard_keys_to_parent`가 참이고 `secret`이 아니면 위의 복사·잘라내기·붙여넣기 조합에 nullopt를 돌려준다. 읽기 전용 갈래 뒤, `multiline` 갈래 앞이다. `navigation_keys_to_parent`와 같은 꼴이다.
- **[그림 클립보드](image-clipboard-design.md).** `html`은 그 문서의 두 구조체 끝 칸이고 기존 칸은 그대로다. `rtf`는 없고(결정 8), 입력 thread에서 짓는 여러 형식 복사도 없다(결정 7).
- **능력 칸.** HTML은 두 플랫폼 모두 다뤄 `ui_platform_capabilities`에 칸을 두지 않는다.

## 확인

- `tests/rich_text_html_tests.cpp`(luil_core_tests): 쓰기·읽기 왕복, 이스케이프와 태그 닫힘, 허용 서식과 링크 scheme, 버리는 요소, 블록·표·공백·문자 참조, 한도와 깨진 UTF-8에서 물러서기.
- `tests/rich_text_tests.cpp`(luil_core_tests): `rich_text_copy_request`가 싣는 글·HTML, `rich_text_paste`가 답마다 넣는 것과 실행 취소 한 걸음, key handler가 고정 조합을 옮기는 명령.
- `tests/clipboard_image_tests.cpp`(luil_core_tests): 손으로 쓴 `operator==`가 `html`을 견주는지.
- `tests/key_propagation_tests.cpp`와 `tests/text_area_element_tests.cpp`(luil_core_tests): `clipboard_keys_to_parent`가 snapshot에 실리고 고정 조합이 칸 밖에 닿는지, `secret`이거나 플래그가 꺼진 칸은 칸이 처리하는지.
- `tests/win32_image_clipboard_tests.cpp`(luil_tests): `cf_html_block`의 머리 offset, `cf_html_fragment`가 거절하는 offset, 블록 차례. `[system]` 태그 test는 실제 클립보드에 글·HTML을 넣고 되읽는다. [파일 클립보드 테스트](file-clipboard-design.md#win32-클립보드-테스트)처럼 `LUIL_CLIPBOARD_TESTS=1`일 때만 실행한다. 시작 전 클립보드의 글과 HTML을 보관해 끝에 되돌리지만 나머지 형식은 복구하지 못한다.
- `tests/demo_gallery_tests.cpp`·`tests/mobile_demo_page_tests.cpp`(luil_core_tests): 데모 단추가 짓는 복사·붙여넣기 요청과 답을 넣은 뒤의 상태.

데모. 서식 칸의 단추 `rich-copy`·`rich-paste`와 label `rich-clipboard`가 교환을 보인다. label의 수는 실은 HTML을 다시 거른 값이라 왕복을 함께 보인다.

## 범위 밖

- RTF 쓰기·읽기, luil 전용 클립보드 형식, 인라인 그림 붙여넣기.
- 마크다운 쓰기와 마크다운 불러오기, 자체 JSON 형식.
- 블록 서식의 교환(제목 크기, 목록 기호, 표 모양). 2단계 블록이 서면 같은 쓰기·읽기에 더한다.
- Android 터치 편집 메뉴의 서식 복사.

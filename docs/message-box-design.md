# 확인 대화 상자

제목, 본문, 단추 행을 담은 modal 대화 상자를 한 번에 짓는다. 앱은 단추의 key·글·역할과 결과를 받을 메시지만 준다. scrim, 초점 가둠, Esc는 [modal_host_element](../include/luil/ui/modal_host_element.h)가 맡고 크기는 내용에서 나온다. 공개 형식은 [message_box.h](../include/luil/ui/message_box.h)의 `message_box_config`·`message_box_button`과 `make_message_box`다.

심각도 글리프와 낱말은 정보 막대가 세운 `ui_severity`([severity.h](../include/luil/ui/severity.h))와 비공개 [severity_paint.h](../src/ui/severity_paint.h)를 쓴다. 표준 단추의 기본 문구는 [default-text-design.md](default-text-design.md)의 헤더 규칙을 따른다.

## 문제

앱이 확인 대화 상자를 만들려면 modal host, 표면, 본문 stack, 단추 행을 손으로 이어야 한다. 데모의 대화([basics_page.cpp](../examples/demo/basics_page.cpp) 696~807행의 `add_overlay`·`make_dialog_body`·`make_dialog_buttons`)가 그 조립이고, 모바일 데모([basics_page.cpp](../examples/mobile_demo/basics_page.cpp) 460~573행)가 거의 같은 복사본이다.

- 높이를 어림한다. 대화 높이는 `caption_height + 148`이고 본문은 한 줄 label이다. host는 앱이 준 `content_height`를 그대로 쓰고 내용에 묻지 않는다([modal_host_element.cpp](../src/ui/modal_host_element.cpp)의 `arrange` 87~88행). 본문이 길어지거나 글자 크기가 커지면 앱이 숫자를 다시 적어야 한다.
- 좁은 화면의 폭을 앱이 줄인다. 모바일 데모가 `min(360, width / scale - 2 * page_padding)`를 적는다. 단추 행이 넘칠 때 쌓는 규칙은 어느 데모에도 없다.
- 채움과 초점이 어긋난다. 데모는 취소에 `focus_entry`를, 초기화에 `default_button`과 강조 채움을 둔다. Enter는 초점 element를 먼저 실행하고 기본 버튼은 그 뒤다([ui_interaction.cpp](../src/ui/ui_interaction.cpp)의 `process_activation_key`가 `process_default_key`보다 앞, 3266·3325행). 코드 순서대로 읽으면 대화가 뜨자마자 친 Enter는 취소를 누르고, 채움은 Enter의 자리를 잘못 말한다. 데모의 안내 글도 같은 말을 한다. 본문 아래 줄이 "Esc로 닫고 Enter로 확인한다"인데([basics_page.cpp](../examples/demo/basics_page.cpp) 768행) 초점은 취소에 있다.
- 닫는 길이 여럿이고 각자 메시지를 단다. 취소, 초기화, 캡션 ×, Esc, 바깥 누름이 `dialog_intent { false }`를 따로 내고 초기화는 메시지 둘을 낸다. 모바일은 뒤로 가기도 따로 건다([app.cpp](../examples/mobile_demo/app.cpp) 253행). 하나를 빼먹으면 대화가 열린 채 남는다.
- 심각도 글리프와 접근 이름의 심각도 낱말이 없다.

## 공개 형식

```cpp
// include/luil/ui/message_box.h
inline constexpr float message_box_default_width { 360.0f };  // 논리 픽셀
inline constexpr float message_box_screen_margin { 16.0f };  // 자리 가장자리와 상자 사이의 최소 여백
inline constexpr float message_box_button_minimum_width { 88.0f };

enum class message_box_role
{
    normal,
    accept,  // 긍정. Enter의 대상이고 강조색이다
    reject,  // 거절. Esc·바깥 누름·뒤로 가기의 결과다
    destructive,  // 되돌릴 수 없는 일. 오류색이고 Enter의 대상이 되지 않는다
};

struct message_box_button
{
    std::u8string key {};  // 한 상자 안에서 겹치지 않는다. 눌림이 낼 결과의 이름이자 단추 owner의 한 부분이다
    std::u8string text {};
    message_box_role role { message_box_role::normal };
};

struct message_box_check  // "다시 묻지 않기" 같은 칸이다. 켜졌는지는 앱 상태다
{
    std::u8string label {};
    bool checked { false };
    ui_action toggle {};
};

struct message_box_config
{
    std::u8string owner {};  // host·내용·단추의 owner다
    std::optional<ui_severity> severity {};  // 있으면 제목 앞에 글리프를 그리고 접근 이름에 낱말을 붙인다
    std::u8string title {};
    std::u8string body {};
    std::vector<message_box_button> buttons {};  // 왼쪽에서 오른쪽, 쌓이면 위에서 아래의 순서다
    std::optional<message_box_check> check {};
    // 단추 눌림, Esc, 바깥 누름이 낸 결과를 앱 메시지로 바꾼다. 비면 단추도 Esc도 메시지를 내지 않는다.
    std::function<input_action(std::u8string_view key)> result {};
    bool outside_dismisses { true };  // 거짓이면 바깥 누름은 흡수만 한다
    ui_element_id focus_return {};  // 닫힌 뒤 초점이 돌아갈 바깥 자리 (modal_host_config와 같다)
    float width { message_box_default_width };
    float control_size { 0.0f };  // 단추 높이다. 0이면 `text_button_height`. 터치 앱이 올린다
    std::u8string severity_name {};  // 비면 기본 문구(정보·성공·경고·오류)
};

[[nodiscard]] std::unique_ptr<modal_host_element> make_message_box(message_box_config config);
// Esc가 낼 결과다. 닫는 길이 없으면 nullopt다. 앱이 뒤로 가기(`ui_frame::back`)에 단다.
[[nodiscard]] std::optional<input_action> message_box_dismiss_message(const message_box_config& config);
[[nodiscard]] ui_element_id message_box_button_id(std::u8string_view owner, std::u8string_view key);
[[nodiscard]] ui_element_id message_box_check_id(std::u8string_view owner);  // 확인 칸의 id (결정 7)
// 표준 단추의 key 상수다: message_box_ok_key·message_box_cancel_key·message_box_yes_key·message_box_no_key (u8"ok"·u8"cancel"·u8"yes"·u8"no")
// 표준 단추다. 글이 비면 기본 문구(확인·취소·예·아니요)다. key는 ok·cancel·yes·no다 (`message_box_ok_key` 같은 상수도 둔다).
[[nodiscard]] message_box_button message_box_ok(std::u8string text = {});  // accept
[[nodiscard]] message_box_button message_box_cancel(std::u8string text = {});  // reject
[[nodiscard]] message_box_button message_box_yes(std::u8string text = {});  // accept
[[nodiscard]] message_box_button message_box_no(std::u8string text = {});  // reject
```

```cpp
// include/luil/ui/modal_host_element.h, modal_host_config 끝 (결정 1)
// 참이면 내용에게 높이를 묻는다 (`ui_element::preferred_size`, 배치 문맥의 측정기·치수·배율).
// 표면이 있으면 표면이 아니라 안쪽 내용에게 묻는다. panel은 크기를 답하지 않는다. 답이 없으면 `content_height`다.
bool fit_height { false };
// 0보다 크면 내용의 폭과 높이를 자리에서 이 여백(논리 픽셀)의 두 배를 뺀 값으로 자른다. 0이면 자르지 않는다.
float edge_margin { 0.0f };
```

```cpp
luil::message_box_config box {};
box.owner = u8"reset";
box.severity = luil::ui_severity::warning;
box.title = u8"카운터를 0으로 되돌릴까요?";
box.body = u8"누른 횟수가 사라진다.";
box.buttons = { luil::message_box_cancel(), { .key = u8"reset", .text = u8"초기화", .role = luil::message_box_role::destructive } };
box.result = [](const std::u8string_view key) { return luil::make_app_action(reset_dialog_result { std::u8string { key } }); };
box.focus_return = luil::ui_element_id { kind_dialog_open };
auto host { luil::make_message_box(std::move(box)) };
host->arrange({ { 0.0f, 0.0f, width, height }, scale });  // 지금 데모가 하는 배치 그대로다
root.add(std::move(host));
```

## 규칙

**구성.** host(`modal_host`, 접근 역할 dialog) 안에 표면 panel(`surface_background`, 모서리 8, `divider` 1px 테)이 서고, 그 안에 비공개 내용 element 하나(`message_box`)가 선다. 제목·본문·글리프는 내용이 `draw_text_block`으로 직접 그린다. 단추와 확인 칸만 자식이다. 한 element로 짓는 까닭은 [정보 막대 결정 3](info-bar-design.md)과 같다. 단추를 행으로 둘지 쌓을지는 폭을 알아야 정하는데 stack은 만들 때 방향을 정한다.

**치수.** 논리 픽셀이고 그릴 때 배율을 곱한다. 글은 `measure_context`로 그리기와 같은 글꼴로 재므로 시스템 글자 크기가 커지면 높이가 따라온다.

| 부분 | 값 |
| --- | --- |
| 상자 폭 | `min(width, 자리 폭 - 2 * message_box_screen_margin)` |
| 안쪽 여백 | 사방 20. 글 폭은 안쪽 폭에서 글리프 몫(24 + 12)을 뺀 값이다 |
| 글리프 | `severity`가 있을 때만. 24칸에 크기 20, `severity_color`와 `severity_glyph` |
| 제목 | `body_font_size + 2`, 굵기는 스타일 `font_weights.title`, 줄을 바꾼다 |
| 본문 | `body_font_size`, `body_text` 굵기, 줄을 바꾼다. 제목과 8 |
| 확인 칸 | 본문과 12. `check_element::height_for`와 `control_size` 중 큰 높이의 줄. 칸은 그 줄의 세로 가운데에 서고 자기 높이를 지킨다 |
| 단추 | 높이 `control_size`(0이면 28), 폭 `max(88, preferred_size)`, 사이 8, 글과 20 |

높이는 `20 + 머리 + (칸이 있으면 12 + 칸) + 20 + 단추 영역 + 20`이다. 머리는 글리프 칸과 글 높이 중 큰 쪽이다. 글 열(제목·본문·확인 칸)은 글리프 칸이 있으면 그 오른쪽 36 지점에서, 없으면 안쪽 여백에서 시작하고 단추 영역은 안쪽 폭 전체를 쓴다. 제목과 본문의 글 색은 둘 다 `primary_foreground`이고 크기와 굵기가 둘을 가른다(정보 막대와 같다). 제목이나 본문이 비면 그 몫과 사이 간격(8, 칸이 있으면 12)이 빠진다.

**쌓기.** 단추 폭의 합에 8 × (개수 - 1)을 더한 값이 안쪽 폭 이하이면 한 행이고 오른쪽 끝에 붙인다. 넘치면 모두 안쪽 폭 전체로 쌓고 순서는 그대로 위에서 아래다. 경계(같으면 행)는 비공개 순수 함수 `message_box_stacks_buttons`가 정하고 test가 잠근다. 배율을 곱했다 나눈 폭이 한 부동소수점 단위 어긋나도 경계가 뒤집히지 않게 0.01 논리 픽셀의 여유를 둔다.

**자리가 모자랄 때.** host가 높이를 자리 - 32로 자르면 내용은 그 높이를 받는다. 제목, 확인 칸, 단추는 줄이지 않고 본문의 줄 수를 줄여(`max_lines`) 마지막 줄을 `…`로 줄인다. 한 줄로도 모자라면 아래가 넘쳐 그려진다. 본문 스크롤은 없다. 접근 이름은 전체 본문이다. 줄일 줄 수는 넘치는 높이를 본문 한 줄 높이로 나눈 올림이고 한 줄은 남긴다. 높이를 모르는 자리(0)는 자르지 않는다.

**역할과 키.** 역할이 모두 정한다(결정 3). 초점이 이기므로 첫 초점을 Enter의 대상과 같은 단추에 묶는다.

| 입력 | 결과 |
| --- | --- |
| Enter | 초점이 선 element를 실행한다. 첫 초점이 Enter의 대상이라 뜨자마자 친 Enter는 그 대상이다 |
| Enter의 대상 | 마지막 accept 단추(`default_button`, 강조 채움). destructive는 되지 않는다 |
| 첫 초점(`focus_entry`) | 마지막 accept. 없으면 마지막 reject, 그것도 없으면 destructive가 아닌 첫 단추. destructive뿐이면 첫 초점이 없다(결정 9). 테는 첫 Tab에서 선다 |
| Esc | reject 단추(여럿이면 마지막)의 key를 `result`에 넘긴다. reject가 없고 단추가 하나면 그 단추(destructive면 아니다). 둘 다 없으면 Esc는 앱으로 흐른다 |
| 바깥 누름 | `outside_dismisses`가 참이고 Esc의 결과가 있으면 같은 결과. 아니면 흡수만 한다 |
| 단추 눌림 | `result(그 key)` 하나다 |

닫는 모든 계기가 같은 `result`를 부르므로 앱은 메시지 하나를 받아 닫고 key로 가른다. 열림은 앱 상태이고 host는 메시지만 낸다([modal-dialog-design.md](modal-dialog-design.md)).

**초점과 Tab.** Tab 순서는 자식 순서다(`focus_order`가 tree를 훑는다). 확인 칸, 단추들(준 순서)이다. 칸에 초점이 있으면 Enter는 칸을 켜고 끈다(초점이 이긴다). 단추 행은 focus group이 아니라 단추마다 Tab 자리다.

**접근성.**

- host: 역할 dialog, 이름은 `심각도 낱말 + 제목`(심각도가 없으면 제목)이다. 화면 읽기가 뜨는 순간 말하는 이름이다.
- 내용: 본문이 있으면 `static_text`(이름은 전체 본문), 없으면 구조(none)다. 단추는 그 아래 `button`(Invoke)이고 칸은 `check_box`다. 정보 막대와 같은 모양이다.
- 글리프는 장식이라 접근 노드가 없다. 색만으로 뜻을 말하지 않는다. 고대비는 info·warning·error의 색을 접어도 글리프가 남는다.
- 본문이 열릴 때 함께 읽히는지는 화면 읽기마다 다르다. host는 이름만 내고 본문을 설명으로 따로 싣지 않는다.

**테마·움직임.** 색은 팔레트 역할뿐이고 표면의 `divider` 테가 고대비에서 경계를 남긴다. 움직임이 없어 움직임 줄이기와 무관하다.

**kind.** `ui_element_id.h`의 `end_of_library_kinds` 바로 위에 `message_box`, `message_box_button`을 더한다. 단추의 owner는 상자 owner와 key 사이에 U+001F를 둔다(표의 부품 owner와 같은 꼴이다). 확인 칸은 기존 `check` kind에 같은 꼴의 owner(끝 조각이 `check`)다. 둘 다 공개 helper `message_box_button_id`·`message_box_check_id`가 짓는다. test와 UIA 스크립트에 kind 숫자를 박지 않는다.

## 결정

**1. 크기.** 폭과 높이는 host가 배치할 때 내용에 물어 정한다(`fit_height`·`edge_margin`). 측정 문맥이 배치 문맥이라 줄 수가 어긋나 글이 잘리지 않고, 앱은 창 크기도 배율·측정기도 넘기지 않는다. 직접 짠 대화 상자도 같은 칸을 쓴다. 칸을 켜지 않은 host(기본)는 내용의 크기를 재지 않는다([modal-dialog-design.md](modal-dialog-design.md)).

**2. 결과 전달.** 단추마다 key·글·역할을 주고 눌림·Esc·바깥 누름이 모두 `result(key)` 하나를 부른다. 닫는 모든 길이 같은 메시지라 앱은 받아서 닫고 key로 가르며, 하나를 빼먹지 않는다. 표준 단추는 helper가 key·역할·기본 문구를 채운다. 한 단추가 메시지 여럿을 낼 수 없으므로 앱이 처리기에서 나눈다.

**3. 역할과 Enter·Esc·바깥·첫 초점.** 역할이 모두 정한다(위 표). 채움, 첫 초점, Enter가 한 단추를 가리켜 서로 어긋나지 않는다. destructive는 Enter의 대상도 첫 초점도 되지 않아 뜨자마자 친 Enter가 되돌릴 수 없는 일을 하지 않는다. destructive 단추를 Enter의 대상으로 두려는 대화는 앱이 `modal_host`로 직접 짓는다.

**4. 단추 순서와 쌓기.** 앱이 준 순서 그대로 왼쪽에서 오른쪽으로 놓고 오른쪽 끝에 붙이며, 쌓이면 같은 순서로 위에서 아래다. Tab 순서와 눈 순서가 어긋나지 않는다. 표준 조합은 거절, 긍정 순이다. Windows 관례(긍정이 왼쪽)를 따르려면 앱이 순서를 바꿔 준다.

**5. 제목 줄 형태.** 제목은 본문 안의 줄이고 캡션 바가 없다. 크기가 모두 내용에서 나오고, 끌기 offset과 그 다듬기가 앱에서 사라진다. 닫기 ×와 끌기는 없다. Esc, 바깥 누름, reject 단추가 닫는다.

**6. 안에 담는 것.** 제목·본문·단추 밖에는 심각도 글리프(선택)와 확인 칸 하나를 담는다. "다시 묻지 않기"까지가 표준 확인 대화의 흔한 변형이다. 접히는 세부 내용과 입력 칸은 접힘 상태·스크롤·높이 변화가 따라와 넣지 않는다.

## 구현에서 정한 결정

**7. 공개 helper 둘과 key 상수.** `message_box_button_id`와 함께 `message_box_check_id`와 표준 key 상수 넷이 공개다. owner 꼴(U+001F)이 공개 계약이라 앱과 test가 그 꼴을 손으로 맞추지 않게 하고, `result`에서 표준 key를 가를 때 글자를 반복하지 않게 한다.

**8. 글 열의 시작.** 글리프 칸(24 + 12)은 `severity`가 있을 때만 폭을 잡는다. 없으면 제목·본문·칸이 안쪽 여백(20)에서 시작하고, 있으면 셋 모두 36 오른쪽에서 시작한다. 단추 영역은 늘 안쪽 폭 전체를 쓴다. 글리프가 없는 상자가 빈 36을 남길 까닭이 없다.

**9. 여럿일 때와 모두 위험할 때.** reject가 여럿이면 Esc·바깥 누름·첫 초점은 마지막 reject를 따른다(accept의 "마지막"과 같은 규칙이다). reject·accept가 없으면 첫 초점은 destructive가 아닌 첫 단추에 선다. destructive만 있는 상자는 첫 초점도 Enter의 대상도 없고, 단추가 destructive 하나뿐이면 Esc·바깥 누름의 결과도 되지 않는다. 뜨자마자 친 키가 되돌릴 수 없는 일을 하지 않게 하려는 것이라, 키보드 사용자는 Tab을 한 번 쳐서 단추에 선다.

**10. 확인 칸의 줄.** 칸은 글 열의 왼쪽에 서고 `control_size` 줄 안에서 세로 가운데에 선다. `check_element`가 자기 높이(24)를 고정하므로 터치 앱이 44를 주어도 줄만 44가 되고 칸과 누르는 자리는 24다.

## 플랫폼

**Win32.** 같은 표면 안 modal이라 `win32_window.cpp`·`window_surface.cpp`를 고치지 않는다. UIA는 host가 Window(접근 역할 dialog는 ControlType Window로 간다, `uia_provider.cpp`)와 Name을, 단추가 Invoke를, 칸이 Toggle을 낸다. 고대비와 글자 크기는 위 규칙을 따른다.

**Android.** Java 소스는 0줄이다. 코어 element라 JNI도 unsupported도 없다.

- Esc는 `AKEYCODE_ESCAPE`가 `key_code::escape`로 오므로(`android_input.cpp` 61~62행) 그대로 닫힌다. 뒤로 가기는 플랫폼의 계기라 앱이 `message_box_dismiss_message`를 `ui_frame::back`([app_host.h](../include/luil/app/app_host.h) 380행)에 단다. 모바일 데모는 `basics_page::back_action`으로 단다.
- 좁은 화면은 폭을 `자리 폭 - 32`로 줄이고 단추가 넘치면 쌓는다. 터치 앱은 `control_size`에 44(`touch_height`)를 준다. 소프트 키보드는 입력 칸이 없어 무관하다.
- 접근성은 Android에서 소비되지 않는다([number-input-design.md](number-input-design.md)와 같은 까닭). 모바일 관례인 아래 시트(`sheet_host_element`)는 범위 밖이다.

## 다른 기능과의 관계

- **기본 문구.** 표준 단추의 글은 앱이 `text` 인자로 덮고, 비면 `default_text.h`의 `message_box_ok_label`·`message_box_cancel_label`·`message_box_yes_label`·`message_box_no_label`이다. 공개 helper `luil::message_box_ok`와 이름이 같으면 한정 없이 부를 때 둘이 헷갈려 접미사 `_label`로 가른다. 심각도 낱말은 `severity_name`을 쓴다. `message_box.cpp`에는 한글 리터럴을 두지 않는다(`luil_default_text` 검사).
- **정보 막대.** `ui_severity`와 `severity_paint.h`를 같이 쓴다([정보 막대](info-bar-design.md)). 글리프는 24칸에 20 크기이고 낱말은 화면에 그리지 않고 접근 이름 앞에 붙는다.
- **필드 popup.** 앵커도 `set_open`도 `ui_frame::popups`도 쓰지 않는다. 대화 상자는 tree 안 modal이다. "열림은 앱 상태이고 닫는 모든 계기가 같은 메시지를 낸다"는 원칙만 [분할 버튼](split-button-design.md)의 열림 규약과 같고, 여기서는 `result(key)`다.

## 확인

- `tests/message_box_tests.cpp`(`luil_core_tests`, 고정 폭 측정기): 닫는 모든 길이 `result(key)` 하나를 내고 `message_box_dismiss_message`와 같은지, 역할이 모양·기본 버튼·첫 초점·Esc로 번지는 규칙(destructive 포함), Tab의 차례, 내용에서 나오는 높이와 좁은 자리의 폭, 행과 쌓기의 경계, 모자란 높이에서 본문만 줄이기, 배율 2, 접근성, 표준 단추의 key·역할·문구.
- `tests/modal_host_element_tests.cpp`: `fit_height`가 안쪽 내용의 답을 높이로 쓰고 답이 없으면 `content_height`인지, `edge_margin`이 자르는지, 끈 host의 배치가 그대로인지.
- `tests/default_text_tests.cpp`는 표준 단추 문구 넷을, `tests/raster_draw_tests.cpp`는 표면의 테와 accept 단추 채움을 본다. raster 축은 글꼴을 싣지 않아 글리프 모양은 보지 않는다.
- 데모의 기본 페이지는 열기, 결과 메시지, 닫기를 시험한다. 데스크톱 `basics_page.cpp`는 `<windows.h>`와 비밀 저장소를 불러 `luil_tests`(`tests/basics_page_tests.cpp`)에 있다. 모바일은 `luil_core_tests`(`tests/mobile_demo_page_tests.cpp`)에 있고, 앱 빌드가 만드는 견본 바이트 기호는 빈 바이트 대역 `tests/mobile_demo_assets_stub.cpp`가 대신한다.

## 범위 밖

- 캡션 바, 닫기 ×, 끌기(결정 5). 입력 칸이 든 대화, 세부 내용, 본문 스크롤.
- 아래 시트로 뜨는 모바일 관례(`sheet_host_element`).
- 열릴 때 UIA 알림. 대화 상자는 OS가 이름을 읽는다.
- 플랫폼 관례에 따른 단추 순서(결정 4), 시간이 지나면 저절로 닫히는 대화.
- 앱이 주지 않은 글(제목, 본문, 확인 칸 글, 표준이 아닌 단추 글)의 기본값. [default-text-design.md](default-text-design.md)의 규칙대로 앱이 준다.

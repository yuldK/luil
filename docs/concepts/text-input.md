# 텍스트 입력

한 줄 입력은 [`text_input_element`](../../include/luil/ui/dialog_elements.h)가 사용하는 확정된 초안, 입력 초점, 배치 계산을 분리한다.

| 상태 | 소유자 |
| --- | --- |
| `text`, caret, 선택 | 앱 logic의 `text_edit_state` |
| `interaction_snapshot::focused_input` | input 스레드 |
| bounds, 가로 스크롤, 픽셀↔offset 변환 | `text_input_element` |

앱 logic은 편집 가능한 초안을 유지하고 `text_input_element`는 그 초안에서 만든 `text_input_view` 사본을 보관해 그린다. element를 다시 만들어도 logic의 초안이 유지되므로 입력을 이어 갈 수 있다. 초점은 input controller가 별도로 게시한다.

포인터 x를 UTF-8 byte offset으로 바꾸는 `offset_at()`은 배치에 사용한 글꼴과 측정기, 가로 스크롤을 동일하게 사용해야 한다. `text_measurer`만 주입받으므로 입력 controller도 픽셀 계산을 공유할 수 있다. `scroll_for()`는 caret이 보이는 최소 이동량을 순수 함수로 계산한다.

여러 줄을 그리는 커스텀 element는 `offset_at_point(x, y, measurer)`를 재정의해 줄 높이와 세로 스크롤까지 반영한 UTF-8 byte offset을 반환한다. 좌표는 element가 속한 창의 물리 픽셀이다. 클릭·드래그 선택·터치 탭·길게 누르기는 이 함수를 사용하며, 기본 구현은 y를 무시하고 기존 `offset_at(x, measurer)`를 호출한다.

여러 줄 붙여넣기를 허용하는 element는 `text_input()`이 반환하는 `text_input_snapshot::multiline`을 참으로 둔다. Ctrl+V·Shift+Insert와 Android 편집 메뉴는 이 값을 `clipboard_paste_request::multiline`로 전달한다. 직접 붙여넣기 요청을 만드는 앱도 이 플래그를 지정할 수 있다. 참이면 줄바꿈과 탭을 보존한다. 이 플래그는 기본 `text_input_element`의 그리기를 바꾸지 않는다.

**한 줄 칸(기본값 거짓)에는 첫 줄바꿈이나 탭 앞까지만 들어간다.** 끝에 줄바꿈이 붙은 암호와 토큰이 보이지 않는 글자 없이 들어가고, 여러 줄을 붙이면 첫 줄만 남는다. 첫 글자부터 줄바꿈이면 아무것도 넣지 않는다. 규칙은 [`single_line_paste_text`](../../include/luil/ui/ui_events.h) 하나이고 host가 클립보드 글을 칸에 넣기 전에 부른다. 편집 요청(`insert`)은 대상이 한 줄 칸인지 싣지 않고 붙여넣기 상한은 실제로 넣을 글을 재야 해서, 앱 쪽 적용이 아니라 host의 일이다.

| 플랫폼 | 한 줄 칸에 여러 줄을 붙이면 |
| --- | --- |
| Windows | 첫 줄만 |
| Android의 편집 메뉴·Ctrl+V | 첫 줄만 |
| Android의 입력기(키보드의 클립보드 제안 등) | 첫 줄만. 다만 GameTextInput의 한 줄 거르개가 LF를 네이티브에 닿기 전에 지우므로 LF로만 나뉜 줄은 이어 붙어 온다 (아래 "Android IME") |
| iOS의 입력기(키보드의 제안·받아쓰기 등) | 첫 줄만. Android와 같은 `ime_session`을 지난다 |
| macOS·iOS의 붙여넣기 | 첫 줄만 |

```cpp
struct text_input_view
{
    std::u8string text;
    std::size_t caret, anchor;
    bool composing;
    std::u8string composition_text;
    std::size_t composition_caret, composing_begin, composing_end;
    std::uint64_t applied_sequence;
};
```

IME 조합 중에는 확정 `text`를 바꾸지 않고 화면에 표시할 전체 문자열을 `composition_text`에 둔다. element는 그 값을 그리고 `composing_begin`부터 `composing_end`까지 표시한다. 확정 시 앱은 한 번의 `replace_all`로 초안을 갱신하므로 조합 단계가 undo 기록에 쌓이지 않는다.

조합 중에 마우스·펜·터치로 창을 누르면 Windows 표면은 누름을 input thread에 넘기기 **전에** TSF 조합을 확정한다(`tsf_input_session::commit_composition`). Android host도 같은 자리에서 IME 조합을 확정한다(`ime_session::commit_composition`). 터치는 뗄 때 caret을 놓지만 확정은 누를 때 한다. 확정 글의 `replace_all`이 앱 inbox에 먼저 들어가고 누름이 낸 caret 이동·끌기 선택이 그 뒤에 적용되므로, caret은 누른 자리로 가고 끌면 선택이 잡힌다. controller는 아직 조합 중인 tree로 자리를 재므로, 칸의 `offset_at`·`offset_at_point`는 조합 중에도 표시 문서(`displayed_text()`)에서 offset을 찾는다. 확정된 글이 곧 그 문서다. popup 표면은 자기 TSF 연결이 없어 앵커 표면의 연결로 확정한다. 그래서 앵커 칸에서 조합하다 popup의 후보를 눌러도 확정 글 위에 그 후보가 선다.

앱은 `make_text_input_view(state, composition, target)`로 확정 초안과 해당 target의 조합 표시를 합칠 수 있다. `text_input_view::displayed_text()`는 조합 중 화면에 보이는 전체 문자열을 반환한다. 점진 검색은 `search_query(view, any_match)`를 사용하면 표시 문자열이 아무 결과도 맞히지 못하는 조합 단계에서 비어 있지 않은 확정 문자열로 물러설 수 있다. 확정 문자열이 비어 있으면 표시 문자열을 그대로 쓴다.

### 조합 중에 앱이 글을 바꿀 때

앱의 글이 이긴다. 조합하는 동안 앱이 같은 칸의 글을 바꾸면(자동 완성, 원격 동기화, 시간이 되어 비우기) 조합을 끝내고 앱의 글을 입력기에 싣는다. 조합 중이던 음절은 버린다. 조합을 살려 두면 조합이 끝날 때 옛 글을 바탕으로 한 전체 글이 앱의 변경을 덮고, 앱도 사용자도 그것을 모른다. 웹 브라우저에서 스크립트가 값을 바꿀 때와 같은 동작이다. caret이나 선택만 바꾼 것은 글을 바꾼 것이 아니어서 조합을 이어 간다.

막는 자리는 둘이다.

- **입력기 연결.** 새 tree의 확정 글이 조합의 바탕과 다르면 조합을 버린다 (Windows의 `tsf_input_session::synchronize`, macOS host의 `synchronize_text_input`, Android와 iOS의 `ime_session::synchronize`). 입력기가 앞서 보낸 편집이 아직 처리되지 않았으면 기다린다. 기다림을 끝내는 때는 아래에 있다. 사용자가 먼저 누른 키의 답으로 바뀐 글은 앱이 바꾼 것으로 보지 않는다 ([먼저 누른 키의 답](#먼저-누른-키의-답)).
- **초안.** 입력기의 `replace_all`은 바탕으로 삼은 글을 `text_edit_request::base`에 싣는다. `apply_text_edit`은 초안의 글이 그 바탕일 때만 바꾸고, 아니면 글을 두고 처리 번호만 옮긴다. 입력기가 아직 보지 못한 앱의 변경도 이렇게 지킨다. 앞 편집을 필터가 다듬었으면 바탕도 같은 필터로 다듬어 견준다. 새 구간만 다듬는 필터(숫자 칸)는 다듬은 때의 두 글을 초안에 적어 두고 그것으로 견준다. 친 글자 하나를 버린 초안에서는 바탕과 초안이 갈리는 구간을 필터에 걸어, 초안의 것과 같으면 필터가 다듬은 것으로 본다. 필터가 다듬은 적 없는 초안에서는 그러지 않는다. 바탕에만 있는 글은 앱이 지운 것이다.

바탕은 판본 번호가 아니라 글이다. 번호는 입력기가 앞서 보낸 편집과 caret 이동에도 오르므로, 번호로 견주면 빠르게 이어 친 글이 거절된다.

Android에는 두 자리가 다 가리지 못하는 틈이 있다. GameTextInput의 상태에는 번호가 없어, 앱의 글을 IME에 넘기기 직전에 IME가 낸 상태가 뒤늦게 도착하면 앱의 새 글을 바탕으로 한 편집으로 읽는다. 그때는 옛 글을 바탕으로 한 입력이 받아들여져 앱의 변경이 덮일 수 있다.

Windows의 입력기 연결은 보낸 편집의 답을 이렇게 읽는다.

- **앱이 늦으면 기다린다.** 확정 글과 처리 번호가 편집을 보낼 때 본 그대로면 앱이 아직 처리하지 않은 것이다. 앱이 오래 멈춰도 조합과 이어 친 글을 지킨다. 여기서 옛 글을 앱의 글로 읽으면 그 위에 이어 친 음절이 바탕이 달라 모두 거절된다. 밀린 편집을 하나씩 처리하는 동안에도 남은 편집의 답을 기다린다.
- **답이 오면 앱의 글이 이긴다.** 마지막 편집의 번호까지 왔는데 글이 입력기의 글과 다르면(필터가 글자를 버렸거나 앱이 바꿨다) 조합을 버리고 앱의 글을 싣는다.
- **답 없이 다른 글이 오면** 500ms까지 기다린다. 먼저 바뀐 글일 뿐 편집의 답이 뒤따라올 수 있기 때문이다. 그 뒤에는 앱의 글을 싣는다.
- **처리 번호가 이어지지 않으면 기다리지 않는다.** 번호가 작아졌으면 앱이 초안을 새로 지은 것이라 곧바로 앱의 글을 싣는다. 새 초안의 번호가 앞선 번호와 똑같이 0이면 글과 번호로는 아직 처리하지 않은 것과 구별되지 않는다. 편집을 실은 메시지의 표(`app_host::acquired_tree_ticket`)로 가린다. 처리하지 않았으면 앱이 얼마나 멈추든 기다리고, 처리했는데 그대로면 그때부터 500ms까지만 기다린다.
- **번호를 돌려준 적 없는 앱**에서는 보낸 글이 그대로 돌아온 것을 답으로 보고, 조합 중에만 500ms까지 기다린다. 표로 처리한 것을 아는 편집까지의 글이 왔으면 거기까지를 답으로 보고 남은 편집을 기다린다.
- **입력기가 먹지 않은 글자도 기다린다.** 조합을 끝낸 Space는 창의 `WM_CHAR`에서 controller를 거쳐 번호 없는 `insert`로 앱에 간다. 앱이 늦으면 다음 음절의 조합이 그 글자보다 먼저 시작하므로, 창은 글자를 보낸 뒤 입력기의 그림자에도 넣는다(`tsf_input_session::note_typed_character`). 앱이 그 글자를 처리했는지는 아래의 키처럼 표로 안다. 받았든 버렸든 조합은 돌아온 글 위로 옮긴다. 표를 달지 않은 글자에서는 그 글자까지 들어간 글이 돌아온 것을 답으로 본다. 그때 앱이 버린 글자에는 답이 없다. 조합이 없으면 앱이 앞선 편집에 답하는 데 걸린 시간의 두 배(50ms에서 500ms 사이)만 기다렸다가 앱의 글로 돌아가고, 조합 중이면 글이 바뀌거나 조합이 확정될 때까지 둔다. 조합 중에 온 앱의 글이 먼저 넣은 글자만 빠진 것이면(빈칸을 버리는 칸) 조합을 버리지 않는다. 확정한 글은 필터를 다시 지나 앱의 글이 되고, 입력기는 조합이 끝난 뒤 그 글을 싣는다. 화살표, Enter, 붙여넣기는 결과를 미리 알 수 없어 그림자에 먼저 넣지 않는다.

Android와 iOS의 `ime_session`도 확정 글과 처리 번호로 같은 판정을 한다. 다른 것은 둘이다.

- **번호를 돌려준 적 없는 앱에서는 조합이 없어도 500ms까지 기다린다.** IME의 상태는 비동기로 오가므로, 처음 친 글의 답이 오기 전에 앱의 옛 글을 실으면 이어 친 글자가 그 위에 섞인다.
- **빈칸을 따로 기다리지 않는다.** 소프트 키보드의 Space와 지우기는 글자 경로가 아니라 IME의 상태로 와서 번호 있는 편집이 된다. 하드웨어 키보드의 글자가 키 경로로 오면 아래의 키처럼 기다린다.

한도로 끝나는 기다림에는 앱이 새 tree를 내지 않을 수 있다. host는 `ime_session::focus_wait_deadline`의 시각에 깨어 다시 묻는다.

#### 먼저 누른 키의 답

Enter, 화살표, 붙여넣기, 실행 취소는 input thread와 앱을 거쳐 늦게 글을 바꾸고, 그 결과는 미리 알 수 없다(보내고 비우는 칸도 있다). 그 답이 오기 전에 시작한 조합은 버리지 않고, 답으로 온 글과 caret 위로 옮긴다. Windows와 Android의 입력기 연결이 [`composition_overlay`](../../src/host/composition_overlay.h)로 함께 하는 일이다.

- **입력기의 문서는 바꾸지 않는다.** 살아 있는 조합 밑의 글은 바꿀 수 없다. 키를 보낸 때부터 입력기의 문서를 앱의 글과 갈라 두고, 화면의 조합 표시와 후보 창 자리, 확정만 앱의 글 위에 짓는다. 답이 오고 조합이 끝나면 입력기에 앱의 글을 싣는다.
- **확정은 바탕 없는 `insert`로 보낸다.** 앱의 caret에 들어가고 앱의 글을 덮지 않는다. 입력기가 글을 쓰지 않고 선택만 옮겼으면 넣을 글이 없다. 고른 글을 새 글로 보내지 않는다. 고른 구간이 아닌 곳을 바꾸는 확정만 바탕을 실은 `replace_all`로 보내고, 그 사이 글이 바뀌었으면 앱이 거절한다.
- **답이 왔는지는 표로 안다.** 키에 단 `report_ticket`의 알림이 오면 그 키의 메시지는 이미 앱의 inbox에 있다. 그때까지 접수된 표(`app_host::posted_app_message_ticket`)를 모두 처리한 tree에는 키의 답이 실려 있다. UI thread가 앱에 곧바로 보내는 편집(붙여넣기, 잘라내기, 확정 동작)은 보낸 직후의 표를 기다린다.
- **답 뒤의 변경은 앱이 바꾼 것이다.** 조합을 버린다. 답을 기다리는 동안 앱이 스스로 바꾼 글은 키의 답과 갈리지 않는다. 그때는 조합이 이어지지만 앱의 글은 남는다.
- **구간을 바꾸는 조합(재변환)은 옮기지 않는다.** 그 사이 글이 바뀌면 버린다. 원래 글은 앱에 남는다.
- **기다림에는 끝이 있다.** 키를 처리했다는 알림이 500ms 안에 오지 않으면 처리한 것으로 본다. 앱이 확정을 처리하고도 번호와 글을 옮기지 않으면 처리한 때부터 500ms까지만 기다린다. 앱이 메시지를 처리하지 못한 동안에는 한도가 없다. 그동안의 앱의 글은 옛것이고, 멈춘 앱은 글을 바꾸지도 않는다.

iOS host는 키에 표를 달지 않는다. 키의 답이 돌아오기 전에 시작한 조합은 앱이 글을 바꾼 것으로 보고 버리고, 번호가 0인 초안의 첫 편집은 500ms까지만 기다린다.

입력기가 가려내지 못하는 것이 남아 있다.

- 앱이 편집을 버리고 번호도 옮기지 않으면 그 편집의 답은 오지 않는다. 표를 아는 host에서는 앱이 처리한 때부터 500ms 뒤에 입력기가 앱의 글로 돌아간다. 메시지를 받아 두고 500ms보다 늦게 적용하는 앱에서는 그 사이에 이어 친 음절도 버려질 수 있다. 표가 없는 host에서는 다음 편집의 답이 오거나 초점이 칸을 떠나거나 칸이 읽기 전용이 될 때 돌아간다.
- 앱이 메시지를 받고 글은 나중에 바꾸면(배경 작업을 거쳐 비우는 칸) 표로는 답이 이미 온 것이다. 뒤늦은 변경은 앱이 바꾼 것으로 보고 조합을 버린다.
- 확정과 조합 표시는 input thread를 거치지 않는다. 키가 input thread에 밀린 동안 음절을 확정하면 그 음절이 키보다 먼저 앱에 닿는다. 글은 남지만 차례가 바뀐다(Enter 앞에 들어간다).
- 포인터 누름에는 표가 없다. 누름이 옮긴 caret이 돌아오기 전에 시작한 조합은 옛 caret에 선다.
- 앱이 확정 글을 다듬으면 그 위에 선 다음 조합은 버려진다. 다듬은 것과 앱이 바꾼 것이 갈리지 않는다. 먼저 누른 키나 글자의 답을 기다리는 동안이면 옮긴다.

앱이 지킬 것은 넷이다. 정책이 `text_edit_request`를 다른 메시지로 옮길 때 `base`와 `sequence`를 보존한다. `text_input_view::text`에는 초안의 글을 그대로 싣는다. 자릿수 구분 같은 꾸민 글을 실으면 바탕이 초안과 어긋나 입력기의 확정이 거절된다(필터가 꾸밈을 걷어 내면 맞는다). 사용자가 치는 동안에는 까닭 없이 초안을 바꾸지 않는다. 바꿀 때마다 조합 중이던 음절이 사라진다. 보내고 비우는 칸은 초안을 새로 대입하지 않고 `text_edit_set_text`로 비운다. 새로 대입하면(`draft = {}`) 처리 번호가 끊긴다. Windows, Android, iOS의 입력기는 그래도 앱의 글을 싣지만, 앞선 초안의 번호도 0이었으면 500ms 뒤에야 싣고 그 사이에 이어 친 음절은 버려질 수 있다. Windows와 Android에서 사용자의 키가 비운 것이면 기다리지 않고, 이어 친 음절도 빈 칸 위로 옮긴다. macOS의 입력기도 앱의 글을 싣고, 앞선 초안의 번호도 0이었으면 마지막 확정에서 500ms가 지난 뒤에야 싣는다.

macOS의 입력기 연결도 같은 규칙으로 답을 읽는다([`committed_shadow`](../../src/macos/ime_document.h)). 다른 것은 이렇다.

- **보통의 확정은 `insert`라 바탕을 싣지 않는다.** 글 전체를 바꾸지 않아 앱의 변경을 덮지 않는다. 바탕은 구간을 바꾸는 확정(재변환, 악센트 고르기)의 `replace_all`에만 싣는다.
- **앱이 답하는 데 걸린 시간을 재지 않는다.** 앱이 버린 글자는 100ms만 기다린다(`typed_wait`). 그 안에 시작해 그 글자 위에 선 조합이 있으면 글이 바뀌거나 조합이 확정될 때까지 둔다. 번호를 돌려준 적 없는 앱에서는 조합 중이 아니어도 500ms까지 기다린다.
- **답을 기다리는 동안의 구간 바꾸기는 거절될 수 있다.** 보통의 확정은 `insert`라 필터가 다듬은 두 글 대신 다듬었다는 표시만 초안에 남는다. 새 구간만 다듬는 칸(숫자 칸)에서 앞 확정을 다듬은 답이 오기 전에 구간을 바꾸면, 바탕과 초안이 갈리는 구간을 필터에 걸어 견준다. 그 답이 초안의 것과 다르면 그 바꾸기가 거절되고, 입력기는 앱의 글로 돌아간다.
- **칸이 tree에서 사라진 것은 글을 바꾼 것으로 보지 않는다.**

### 편집의 처리 번호

IME의 편집에는 `text_edit_request::sequence`가 실린다. 앱은 `apply_text_edit`로 처리하고
`make_text_input_view`로 snapshot을 만들면 처리 번호가 자동으로 왕복한다. 편집이나 view를 직접 구현하는
앱은 거른 입력을 포함해 처리 완료 번호를 `text_edit_state::applied_sequence`에서
`text_input_view::applied_sequence`로 보존해야 한다. IME는 최신 번호가 돌아오기 전의 중간 snapshot을
무시하므로 빠른 타이핑이 되돌아가지 않는다.

### 붙여넣기 상한

붙여넣기 한 번이 받는 글은 `default_max_paste_units`(1,048,576 UTF-16 코드 단위, 줄 끝 CRLF는 둘)까지다. 넘는 글은 **일부만 넣지 않고 통째로 받지 않는다.** 클립보드의 크기는 다른 프로세스가 정하고 붙여넣기는 UI thread에서 글을 옮겨 담으므로 상한을 두며, 긴 로그·문서는 들어오는 크기다. 잘라 넣으면 사용자는 뒤가 빠진 것을 모른 채 저장한다. 한 줄 칸은 첫 줄의 길이를 잰다. Windows에서 탐색기로 복사한 파일을 경로로 붙일 때도 같은 상한이다.

상한과 알림은 네 플랫폼(Windows·macOS·iOS·Android)이 모두 지킨다. 붙여넣기 요청에 거는 것이라 입력기를 거쳐 들어오는 글(키보드의 클립보드 제안 등)은 재지 않는다.

상한은 글(`clipboard_data::text`)의 길이만 잰다. 글이 상한 안이면 HTML 조각은 이 상한과 견주지 않고 읽는다(Windows만 16 MiB를 넘는 조각을 버린다). Android의 칸 붙여넣기에서 글 URI 항목은 시스템의 `coerceToText`가 Java 쪽에서 글을 다 읽은 뒤에야 길이를 알 수 있어, 상한은 네이티브로 복사하는 것만 막는다.

| 앱이 하려는 일 | 길 |
| --- | --- |
| 넣지 않은 까닭 알리기 | `app_delegate::make_paste_rejected_message`가 `clipboard_paste_rejection`(대상, 길이, 상한)을 받는다. 다루지 않으면 붙여넣기가 아무 일도 하지 않은 것처럼 보인다 |
| 칸마다, 또는 앱 전체의 상한 바꾸기 | `interaction_policy::paste_limit_of(target)`를 재정의한다. 올리거나 `unlimited_paste_units`로 없앤다 |
| 이번 한 번만 받기 | 거절 메시지를 받은 logic thread가 `max_units`를 올린 `clipboard_paste_request`를 `app_host::post_clipboard_request`에 넣는다. 그 사이 클립보드가 바뀌었으면 바뀐 글이 들어온다 |
| 칸에 넣지 않고 글을 직접 읽기 | `max_units`를 올린 `clipboard_data_paste_request`. 넘으면 `clipboard_data::text_too_large`와 `text_units`가 온다 |

### 잘라내기와 응답 순서

일반 텍스트의 Ctrl+X와 Shift+Delete는 복사 요청 하나를 만든다. 복사에 성공했을 때만 선택을 지우는 편집이 앱으로 온다. 정책이 `text_edit_request`를 다른 메시지로 옮길 때는 `cut`을 포함해 요청 전체를 보존한다. 앱은 해당 대상의 초안에 `apply_text_edit`을 적용한다. 내용·버전·선택 방향 중 하나라도 달라졌으면 원문이 남는다. 버전은 `make_text_input_view`가 초안에서 뷰로 옮긴다(초안은 1부터 센다). 뷰를 손으로 지어 버전이 0이면 내용과 선택만 견준다. 이때는 편집했다가 같은 글·같은 선택으로 돌아온 초안을 가려내지 못한다.

Android와 iOS에서 앱이 다른 칸에 초점을 요청하면 이전 칸의 조합을 먼저 확정한다. 앱이 해당 편집을 처리한 뒤 새 칸으로 옮긴다. 이 대기는 500ms를 넘지 않는다. 그 전에 원래 입력이 사라지거나 읽기 전용이 되면 대기를 중단한다. 조합 중에 원래 입력이 화면에서 사라졌으면 조합 글을 그 대상에 한 번 확정해 보내고 기다리지 않는다. 그 사이 읽기 전용이 된 입력에는 보내지 않는다.

### 칸이 받지 않는 Alt 조합

Z·Y·A·C·X·V의 편집 단축키는 Alt가 없을 때만 칸의 것이다. Windows는 AltGr를 Ctrl+Alt로 알리므로, Alt를 보지 않으면 AltGr로 치는 글자가 되돌리기·전체 선택·붙여넣기가 되고 뒤이어 그 글자까지 들어간다. 주 단축키와 Alt를 함께 누른 조합은 다른 글자 키처럼 칸 밖(키 처리기와 앱의 `on_key`)으로 흐른다.

Windows는 편집할 수 있는 칸에 초점이 있는 동안 **AltGr로 글자를 낸 키를 키로 알리지 않는다.** 글자만 칸에 간다. 알리면 앱이 Ctrl+Alt+글자에 둔 명령이 글을 치는 도중에 함께 실행된다. 오른쪽 Alt가 눌렸고 지금 자판 배열이 그 키로 글자(죽은 키 포함)를 낼 때만이다(`altgr_types_character`). 왼쪽 Alt로 누른 Ctrl+Alt, AltGr가 없는 배열, 글자가 나지 않는 키는 그대로 앱에 닿는다. 왼쪽 Ctrl+Alt로도 글자를 내는 배열에서는 명령과 글자가 함께 가므로, 앱은 Ctrl+Alt+글자 명령을 되도록 피한다.

Alt를 든 화살표·Home·End·Page Up·Page Down도 칸이 받지 않는다. Alt+←("뒤로") 같은 앱 단축키가 칸에 초점이 있는 동안에도 닿아야 한다. Alt가 낱말 이동 수정자인 자리(`word_navigation`, macOS의 Option)만 칸의 caret 이동이다.

## 여러 줄 칸

[`text_area_element`](../../include/luil/ui/text_area_element.h)는 줄 바꿈·세로 스크롤·여러 줄 붙여넣기를 받는 칸이다. 한 줄 칸과 같은 초안(`text_edit_state`), 같은 view(`text_input_view`), 같은 편집 명령을 쓴다. 앱은 `text_target_of`에 그 kind를 이름 대고 `apply_text_edit`로 적용하면 된다. `text_input()`이 `multiline`을 참으로 답하므로 붙여넣기는 줄 바꿈과 탭을 보존한다.

**줄은 칸 폭에서 넘겨 접는다.** 배치가 `arrange_context::measure_text()`로 줄을 접어 내용 높이를 정하고, 그리기·포인터 판정·IME 질의는 그 접은 줄(`lines()`)을 그대로 쓴다. UAX #14의 후보(공백·하이픈·슬래시 뒤, 한자·가나 사이)에서 접고, 한국어는 어절에서 접는다. 후보가 없는 긴 낱말은 글자소 사이에서 접는다([줄 나눔 규칙](../line-break-design.md)). 가로로 미는 일은 없다. 큰 글(수십만 바이트)을 받는 칸은 앱이 `text_area_wrap_cache`를 하나 쥐고 `text_area_config::wrap_cache`로 넘긴다. 그러면 frame마다 바뀐 문단만 다시 잰다. 자세한 규칙과 잰 비용은 [자동 줄 넘김](../text-area-wrap-design.md)에 있다.

키의 뜻은 `text_input_snapshot::multiline`을 보고 controller가 가른다. 한 줄 칸의 경로는 그대로다.

| 키 | 여러 줄 칸 |
| --- | --- |
| Enter, Shift+Enter | 줄 바꿈을 넣는다 (`insert "\n"`). 기본 버튼으로 가지 않는다 |
| Ctrl+Enter, Alt+Enter | 칸이 받지 않는다. 앱 단축키로 흐른다 (caret 자리의 링크를 여는 단축키도 앱이 여기에 묶는다 — [text-link-design.md](../text-link-design.md)) |
| ↑, ↓ | 같은 가로 자리의 위아래 화면 줄로 간다. 접은 줄도 한 줄이다. 첫 줄의 ↑는 글의 처음, 마지막 줄의 ↓는 글의 끝이다 |
| Page Up, Page Down | 창에 드는 줄 수에서 한 줄을 남긴 만큼 간다 |
| Home, End | caret이 선 화면 줄의 처음과 끝이다. 접은 줄의 End는 접은 자리에 서고 caret이 그 줄 끝에 붙는다(`caret_upstream`) |
| Ctrl+Home, Ctrl+End | 글의 처음과 끝이다 (`move_line_start`·`move_line_end`) |
| Tab | 칸을 떠난다. 탭 문자를 넣지 않는다 |

줄을 오가는 이동은 지금 caret의 자리(`text_span_bounds`)를 칸에 묻고, 위아래로 옮긴 자리를 포인터처럼 다시 묻는다(`offset_at_point`). 그래서 판정이 클릭과 한 길이다. 짧은 줄을 지나도 처음의 가로 자리를 기억하지는 않는다.

편집하는 코드 글의 구간 색은 [`syntax_highlighter`](../../include/luil/ui/syntax_highlighter.h)가 만든다. 앱이 줄 하나를 칠하는 렉서를 주고, `apply_text_edit` 다음 같은 logic turn에서 `update`를 부르면 바뀐 줄부터 다시 칠한 구간이 `spans()`로 나온다. 그 구간을 `text_area_config::spans`에 넘긴다. 구간은 색(`text_color_role`의 구문 색 여섯 포함)과 굵기·기울임을 싣는다 ([구문 강조](../syntax-highlight-design.md)).

세로 스크롤은 앱 상태다(`scroll_offset`·`scroll`·`scroll_to`). 칸 안의 `scroll_area_element`가 막대·휠·범위 다듬기를 맡는다. caret 따라가기는 controller가 한다. 입력 pump는 새 tree를 받을 때마다 `follow_text_caret()`을 부르고, 초점을 가진 여러 줄 칸의 **caret이나 글이 바뀌었을 때만** caret 줄을 창 안으로 들이는 스크롤 메시지를 낸다. 편집은 logic이 적용한 뒤에야 caret 자리가 정해지므로 그 결과가 실린 tree에서 하는 것이다. 휠로 caret에서 멀리 흘린 frame은 caret도 글도 그대로라 되돌아가지 않는다.

IME 후보 창과 보조 기술의 글 자리는 `text_span_bounds`가 답한다. 구간이 시작하는 화면 줄에서의 자리이고, 여러 줄에 걸치면 그 줄의 끝까지다. 두 방향이 섞인 글에서 구간이 여러 조각으로 갈라지면 모두 품는 사각형 하나다. UIA Text pattern의 줄 단위(`TextUnit_Line`)는 화면 줄(넘겨 접은 줄 포함)이고, 문단 단위는 줄 바꿈으로 나뉜 줄이다(`text_line_starts`).

Android에서는 IME에 넘기는 문서가 여러 줄 칸임을 함께 싣는다(`text_input_document::multiline`). 키보드는 `TYPE_TEXT_FLAG_MULTI_LINE`과 `IME_FLAG_NO_ENTER_ACTION`으로 띄운다. 그래서 Enter 자리가 확정 단추가 아니라 줄 바꿈 단추로 그려지고, IME가 넣은 줄 바꿈은 걷어 내지 않고 글로 둔다. 설정이 같아도 한 줄 칸과 여러 줄 칸 사이를 오가면 키보드를 다시 세운다. Enter 단추의 뜻이 바뀌기 때문이다. 실기기의 Gboard에서 소프트 키보드의 Enter로 줄이 나뉘는 것, 한 줄 칸으로 옮기면 Enter 자리가 다시 "다음" 단추가 되는 것을 확인했다.

자동 줄 넘김은 Android에서도 같다(배치가 접는다). ↑·↓는 화면 줄을 오간다. **Home·End는 화면 줄이 아니라 글의 처음과 끝으로 간다.** 하드웨어 키도 IME가 먼저 받는데, `KEYCODE_MOVE_HOME`·`MOVE_END`는 IME 쪽(GameTextInput 연결)이 선택을 글의 양 끝으로 옮겨 버려 luil의 키 경로로 오지 않는다. 키보드를 내린 뒤에도 같다. 줄 넘김과 상관없는, 줄 바꿈으로 나뉜 줄에서도 같은 한계다. 바꾸려면 IME 연결을 가로채는 Java 코드가 필요해 두지 않는다(앱 쪽 Java 0줄).

## Android IME

IME의 `replace_all`에는 caret과 anchor 및 [처리 번호](#편집의-처리-번호)가 함께 온다.

Android에서는 GameActivity가 주는 GameTextInput이 IME(`InputConnection`)를 맡는다. 앱 쪽 Java 코드는 없다. [`ime_session`](../../src/android/android_text_input.h)이 TSF의 shadow document와 같은 원리로 IME와 초점 칸을 잇는다.

- 초점이 텍스트 칸에 서면 그 칸의 확정 글과 선택을 IME에 넘기고 소프트 키보드를 띄운다. 떠나면 내린다. 사용자가 내린 키보드는 같은 칸을 다시 누르면 다시 뜬다.
- IME가 고친 상태가 오면 조합 범위가 있을 때는 `text_composition_event`로 화면에만 보이고, 조합이 없으면 `replace_all` 하나로 확정한다. 초점이 옮겨 가면 조합 중이던 글을 옛 칸에 확정한다.
- **앱 쪽 글이 바뀌었을 때만** IME에 넘긴다. IME가 고친 글이 logic을 거쳐 돌아오는 동안 앱의 글은 아직 옛것이라, 그 사이에 넘기면 IME가 되돌아간다. 돌아온 글이 IME의 것과 다르면(하드웨어 키, 붙여넣기, 앱의 입력 거르기) 그때 넘긴다. 조합 중에 바뀌었으면 조합을 버리고 넘긴 뒤 IME 연결을 다시 시작한다(`GameActivity_restartInput`). 먼저 누른 키의 답이면 IME의 글은 그대로 두고 조합 표시만 옮긴다. 상태만 바꾸면 자기 조합 버퍼를 이어 가는 IME가 있기 때문이다.
- GameTextInput의 선택·조합 범위는 **UTF-16 코드 단위**이고 글은 Java의 modified UTF-8이다 (`'사'`는 3바이트지만 선택 위치로는 1이다). 둘 다 UTF-8 byte offset으로 옮긴다.
- 하드웨어 키보드의 글자도 IME가 먼저 받는다. Gboard 한국어 모드는 `a`·`b`를 두벌식 `ㅁ`·`ㅠ`로 조합해 IME 상태로 보내므로 키 경로와 겹치지 않는다. IME가 받지 않은 키만 키 이벤트로 온다.
- 키보드의 완료 단추(`IME_ACTION_DONE`)는 Enter 키로 보낸다. 가로 화면에서 전체 화면 편집기로 바뀌지 않게 한다 (`IME_FLAG_NO_EXTRACT_UI`). 이 값은 키보드를 띄울 때마다 정하고 IME 연결을 다시 세운다 — 연결은 창이 초점을 얻을 때 이미 만들어져 있다. Gboard 한국어 자판은 이때도 단추를 "↵"로 그리지만 누르면 완료 동작이 온다. 그래도 IME의 상태에 새로 들어온 것이 줄바꿈 하나(LF)뿐이면 한 줄 칸은 그것을 걷어 내고 Enter로 보낸다. 고른 글이나 조합 글은 지우지 않는다. IME가 그것을 줄바꿈으로 바꿔 보내도 앞의 글과 선택(조합 중이면 조합 글)을 확정한 뒤 Enter를 보낸다. 다만 아래의 거르개가 지운 LF는 여기까지 오지 않는다. 여러 줄 칸은 그 줄바꿈이 곧 글이다 (위의 "여러 줄 칸").
- **다른 글과 함께 들어온 줄바꿈은 Enter가 아니다.** 키보드의 클립보드 제안은 붙여넣기인데, 그것으로 제출되면 누르지 않은 전송이 나간다. host는 IME의 앞 글과 견주어 새로 들어온 구간을 찾고, 그 구간에 붙여넣기와 같은 규칙을 건다. 넣은 자리 뒤의 글과 앱이 이미 담아 둔 줄바꿈은 그대로다. IME 상태는 붙여넣기와 타이핑을 가르지 않으므로 탭도 같은 규칙을 받는다. 자동 고침과 Enter가 한 상태로 오면 Enter로 보지 않는다.
- GameTextInput의 `InputConnection`은 한 줄 칸(`TYPE_TEXT_FLAG_MULTI_LINE`이 없는 칸)에 LF만 지우는 거르개를 건다. 그래서 LF로만 나뉜 여러 줄은 이어 붙은 한 줄로 오고, CRLF는 CR이 남아 첫 줄만 들어간다. 거르개를 바꾸려면 Java 코드가 필요해 두지 않는다.
- 키보드가 올라오면 그 높이를 안전 영역의 아래 가장자리에 더해 앱이 줄어든 크기로 다시 배치한다. 줄어든 frame이 오면 host가 `focus_reveal_event`를 보내고, controller가 `interaction_policy::on_focus_moved`로 초점 칸을 다시 드러낸다. 그래서 키보드가 칸을 가리지 않는다 (policy가 `route_reveal`을 답해야 한다).
- glue는 IME 상태가 바뀌어도 looper를 깨우지 않는다. host가 GameActivity의 IME 알림을 가로채 UI thread를 깨운다.

**긴 글은 IME로 고치지 못한다.** GameTextInput은 칸의 글 전체를 상태로 주고받고 그 버퍼가 65,536바이트다. 버퍼를 넘는 글을 주고받으면 글이 잘리거나 깨질 수 있어, host는 modified UTF-8로 65,520바이트(`ime_text_limit`)를 넘는 글을 IME에 넘기지 않는다. 한글은 글자마다 3바이트라 약 2만 1천 자다. 버퍼보다 작게 잡은 것은 잘려 온 상태를 길이만 보고 가려내기 위해서다. 이 상한은 Android의 것이고 iOS에는 없다. iOS는 같은 `ime_session`을 쓰지만 글을 view의 문서로 넘겨 크기가 정해진 버퍼를 거치지 않는다.

- 상한을 넘는 칸에 초점이 서거나 칸의 글이 상한을 넘게 되면(붙여넣기 등) IME의 상태를 비우고 키보드를 내린다. 그 칸의 IME 상태는 받지 않는다. 글이 상한 안으로 돌아오면 다시 넘기고, 칸을 다시 누르면 키보드가 뜬다.
- IME에서 친 글이 상한을 넘기면 그 입력은 버리고 IME를 앞의 글로 되돌린다.
- 두 경우 모두 logcat에 남기고 `app_delegate::make_text_input_limit_message(target)`로 앱에 알린다. 앱은 이것으로 편집할 수 없다는 안내를 띄운다. 읽기 전용 칸은 알리지 않는다.
- 읽기와 붙여넣기(길게 눌러 여는 편집 메뉴)는 그대로다.

클립보드는 UI thread가 JNI로 `ClipboardManager`를 부른다 ([`android_clipboard.h`](../../src/android/android_clipboard.h)). 붙여넣기는 Windows처럼 그 칸의 `insert` 편집으로 앱에 보낸다. 키보드의 복사·붙여넣기·잘라내기 전용 키(`KEYCODE_COPY` 등)는 Ctrl+C·V·X로 옮긴다.

## Android 키보드 종류와 터치 편집

`text_input_config::input`으로 `text`, `number`, `decimal`, `phone`, `email`, `url` 키보드를 고른다. 숫자의 부호는 `signed_number`로 요청한다. 키보드에 주는 힌트이므로 붙여넣기와 하드웨어 키 입력의 검증은 앱이 맡는다. 암호 칸은 이 종류보다 암호 키보드가 우선한다.

`input.action`은 `done`, `search`, `go`, `send`, `next`, `previous`, `none`이다. `submit`이 있으면 소프트 키보드의 확정 단추에서 실행한다. 비어 있으면 앞의 네 동작은 기존 Enter 처리, `next`와 `previous`는 Tab과 Shift+Tab, `none`은 아무 동작도 하지 않는다. IME가 넣은 줄바꿈도 같은 경로로 온다. 종류가 바뀌어도 글과 선택은 유지하며, 조합 중의 종류 변경은 조합이 끝난 뒤 적용한다. Windows의 Enter 동작은 바꾸지 않는다.

Android host는 우클릭 동작이 없는 텍스트 칸을 길게 누르면 낱말을 고르고 C++ 편집 메뉴를 연다. 복사·잘라내기·붙여넣기·전체 선택이 있으며 텍스트 초점과 키보드는 유지한다. 조합 중에 열면 먼저 확정하고 전체를 선택한다. 전체 선택 후 메뉴가 남아 복사나 잘라내기를 이어서 할 수 있다. 암호 칸은 복사와 잘라내기가 비활성이고, 복사 실패 시 잘라내지도 않는다. 앱이 우클릭 동작을 정했으면 그 동작이 우선한다. 밖을 누르거나 뒤로 가기·Esc·초점 상실로 닫는다. 선택 범위를 끄는 손잡이는 아직 없다.

메뉴, 키보드 종류, 클립보드는 새 Java 소스 없이 기존 Android API를 C++ JNI로 호출한다. 후보 창을 caret에 붙이는 `CursorAnchorInfo`와 IME의 `requestCursorUpdates` 처리는 아직 제공하지 않는다. 현재 GameActivity의 InputConnection을 확장하는 Java 연결이 필요해 별도 항목으로 남긴다.

## macOS 입력기

view의 `NSTextInputClient`가 입력기의 창구다 ([`macos_app.mm`](../../src/macos/macos_app.mm)). 키는 `interpretKeyEvents:`로 입력기가 먼저 보고, 입력기가 넘긴 글자와 명령만 글자·키 이벤트가 된다. 조합 글은 `text_composition_event`로 화면에만 보이고 확정 글은 선택을 대신하는 `insert` 편집 하나로 간다.

- **방금 확정한 글은 그림자로 든다.** 입력기는 앞 음절의 확정(`insertText:`)과 다음 음절의 조합(`setMarkedText:`)을 한 키에 이어서 보내는데, 확정 편집은 logic을 거친 뒤에야 tree로 돌아온다. 조합 표시와 후보 창 자리는 tree의 글이 아니라 확정 글을 미리 넣은 그림자([`committed_shadow`](../../src/macos/ime_document.h)) 위에 선다. 확정 편집에는 `text_edit_request::sequence`를 달고, 그 번호가 `text_input_view::applied_sequence`로 돌아오면 그림자를 버리고 앱의 글을 쓴다. 번호를 옮기지 않는 앱에서는 500ms 뒤에 버린다. 조합을 거치지 않고 글자로 가는 것(조합을 끝낸 Space, 영문, Backspace)도 보내기 전에 그림자에 넣는다. 그 글자가 돌아오기 전에 시작한 음절이 늦게 온 글자 때문에 버려지지 않는다. 화살표, Enter, 붙여넣기는 넣지 않는다. Enter나 붙여 넣은 글이 돌아오기 전에 시작한 음절은 앱이 글을 바꾼 것으로 보고 버린다.
- **입력기가 주변 글을 읽고 바꾼다.** `selectedRange`와 `attributedSubstringForProposedRange:`는 그림자에 조합 글을 넣은 글로 답한다. 자리는 UTF-16이고 글의 처음부터 센다. 입력기가 `replacementRange`를 주면(길게 눌러 고른 악센트, 재변환) 그 구간을 바꾼 글 전체를 `replace_all` 하나로 보낸다. 재변환을 확정 없이 취소하면 원래 글이 남는다. 글을 넘는 구간은 없는 것으로 보고 caret에 넣는다. 한 줄 칸에서는 확정하거나 구간을 바꾸는 글도 첫 줄만 넣는다(`single_line_paste_text`). 조합 중에 온 구간은 보지 않고 늘 조합 글을 바꾼다. 암호 칸의 글은 입력기에 보이지 않는다.
- **읽기 전용 칸의 키는 입력기에 넘기지 않는다.** 넘기면 입력기가 칸에 서지 않는 조합을 쥐고 있다가 다음 칸에서 이어 간다. 글자는 controller가 버리고, 이동·복사 키는 그대로 듣는다. 키를 거치지 않는 조합(받아쓰기)도 세우지 않으며, 조합 중에 칸이 읽기 전용이 되면 조합 글을 확정하지 않고 버린다. Windows의 TSF와 같은 계약이다.

## 암호 칸

`text_input_config::secret`을 켠 칸이다. 글은 앱의 초안에 그대로 있고, 가리는 일은 element와 플랫폼 층이 한다.

| 자리 | 하는 일 |
| --- | --- |
| 그리기 | code point마다 점(●, U+25CF) 하나를 그린다. caret·선택·포인터 위치·후보 창 자리를 모두 점들 위에서 재고 원래 글의 offset으로 돌린다 |
| 보이기 | `reveal`을 켜면 글을 그대로 그린다. 앱이 칸 오른쪽 단추(`clear` 자리, 글리프는 앱이 고른다)로 켜고 끈다. 나머지 규칙은 그대로다 |
| 클립보드 | 복사·잘라내기(Ctrl+C·X, Shift+Delete, Ctrl+Insert, Android 키보드의 복사 키)를 하지 않는다. 보이기를 켜도 같다. 붙여넣기는 된다 — 암호 관리자에서 붙여 넣는다 |
| 낱말 단위 | Ctrl+←·→는 칸 끝으로, Ctrl+Backspace·Delete는 고른 구간 또는 그쪽 끝까지, 더블 클릭은 칸 전체다. 낱말 경계가 공백 자리를 알리기 때문이다 |
| Android 키보드 | `TYPE_TEXT_VARIATION_PASSWORD`와 `IME_FLAG_NO_PERSONALIZED_LEARNING`으로 띄워 키보드가 추천 줄에 글을 띄우지 않고 배우지 않는다. 키보드가 떠 있는 채로 일반 칸과 암호 칸 사이를 옮기면 키보드를 다시 세운다. 보이기는 다시 세우지 않는다 |
| Windows IME | TSF에 문서를 넘기지 않고(초점이 없을 때처럼 빈 document가 초점을 받는다) 창의 IME 문맥도 떼어 낸다 (`ImmAssociateContextEx`). 빈 document만으로는 한글 모드의 IME가 IMM 호환 층으로 자기 조합 창을 띄운다. 그래서 한글 모드여도 IME 창이 뜨지 않고 키는 영문 그대로 `WM_CHAR`로 칸에 간다. 칸을 떠나거나 창이 초점을 잃으면 기본 문맥으로 되돌려 사용자의 한/영 상태가 그대로다 |
| macOS 입력기 | 키를 입력기에 넘기지 않고 자판 배열로 글자를 얻는다 ([`secret_keyboard`](../../src/macos/secret_keyboard.h)). 한글 등 입력기의 자판이 골라져 있으면 마지막에 쓴 영문 배열로 옮기므로 후보 창이 뜨지 않고 영문이 들어간다. 죽은 키(´ 다음 e)는 배열대로 합쳐진다. 암호 칸이 키보드를 받는 동안에는 보안 입력(`EnableSecureEventInput`)을 켜 다른 프로세스의 키 감시를 막는다. 칸을 떠나거나, 창이 키를 잃거나, 앱이 뒤로 가면 끈다. 사용자의 한/영 상태는 그대로다 |
| 보조 기술 | 값은 화면과 같은 점이고 UIA `IsPassword`가 참이다. Text pattern은 내주지 않는다 |

- 결합 문자도 점 하나로 세어, 점이 보이는 글자보다 많을 수 있다.
- IME는 진짜 글을 받는다. 편집하려면 있어야 한다.
- 화면 캡처 막기(`FLAG_SECURE`)는 창 전체의 일이라 앱이 정한다.
- 암호를 담은 문자열은 logic의 초안, snapshot, IME 사본으로 여러 thread를 지나므로 메모리에서 지운다고 보장하지 않는다.
- Android의 "비밀번호 표시"(입력한 글자를 잠깐 보이기) 설정은 따르지 않는다. 늘 가린다.

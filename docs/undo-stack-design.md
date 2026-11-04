# 실행 취소 stack

앱이 한 번의 사용자 동작(항목 삭제, 체크, 순서 바꿈)을 되돌리고 다시 실행하는 기록을 라이브러리가 든다. 칸 하나의 글만 되돌리는 `text_edit_state`의 기록과 달리 칸 밖의 앱 상태를 다룬다. 한 걸음은 앱이 정한 `app_message` 쌍(되돌림, 다시 실행)이고, stack은 그 내용을 읽지도 상태를 바꾸지도 않는다. Qt의 `QUndoStack`이 하는 일 가운데 불변 상태와 메시지 구조에 맞는 것만 가져온다. 공개 형식은 [undo_stack.h](../include/luil/ui/undo_stack.h)의 `undo_stack`·`undo_step`·`undo_macro`와 [undo_commands.h](../include/luil/ui/undo_commands.h)의 `make_undo_commands`다. 둘 다 플랫폼을 모르는 값과 순수 함수이고 logic thread가 쓴다.

## 문제

앱이 칸 밖의 동작을 되돌리려면 기록을 직접 짓는다.

- 지금 있는 되돌리기는 칸 하나의 글 스냅샷뿐이다. `text_edit_state::undo`·`redo`가 시점마다 글 전체를 복사한다([text_edit.h](../include/luil/text/text_edit.h)). 칸 밖에서 바뀌는 상태는 되돌릴 길이 없다. 데모 변경 작업대의 체크·스테이지·버리기가 그렇다([workbench_page.cpp](../examples/demo/workbench_page.cpp)의 `workbench_change_check_intent`·`workbench_stage_all_intent`·메뉴의 `discard`).
- 앱마다 같은 규칙을 다시 짠다. 되돌릴 정보를 어떻게 들지, 끌기 같은 연속 동작을 한 걸음으로 합칠지, 용량을 어떻게 막을지, 저장한 시점을 어떻게 기억할지, 메뉴의 "실행 취소: …" 글과 켜짐을 어떻게 맞출지다. 칸은 합치기(`text_edit_group`)와 용량(`text_edit_history_limit`, `text_edit_history_byte_limit`)을 이미 정했지만 앱은 그 규칙을 가져다 쓸 수 없다.
- 키가 어디로 가는지 앱이 알아야 한다. 초점이 칸이면 Ctrl+Z·Ctrl+Shift+Z·Ctrl+Y는 칸이 먼저 먹는다([ui_interaction.cpp](../src/ui/ui_interaction.cpp)의 `process_text_input_key`, `key_code::key_z`·`key_y` 갈래). [key-propagation-design.md](key-propagation-design.md)의 순서에서 텍스트 칸은 4단계, 앱 정책의 `on_key`는 11단계라 앱 stack은 초점이 칸 밖일 때만 닿는다. 이 경계를 약속해 두지 않으면 앱이 이중으로 반응하거나 닿지 않는 자리를 모른다.
- 명령표(`app_command`)는 있지만 실행 취소·다시 실행 두 항목의 id와 단축키 묶음(Ctrl+Z, Ctrl+Y와 Ctrl+Shift+Z)을 앱마다 다시 적는다. [keyboard_shortcut_tests.cpp](../tests/keyboard_shortcut_tests.cpp)의 다시 실행 예(238~250행)가 그 모양이다.

## 공개 형식

```cpp
// include/luil/ui/undo_stack.h (app_message.h를 include한다)
inline constexpr std::size_t undo_stack_default_steps { 1000 };
inline constexpr std::size_t undo_stack_default_bytes { std::size_t { 32 } * 1024 * 1024 };  // 칸 기록의 상한과 같다

struct undo_step
{
    std::u8string label {};  // 메뉴에 보일 걸음의 이름이다("항목 삭제"). 글은 앱의 말이다.
    app_message undo {};  // 되돌릴 때와 다시 실행할 때 앱이 적용할 메시지다. 둘 다 비어 있지 않아야 한다.
    app_message redo {};
    std::u8string merge_key {};  // 비어 있지 않고 바로 앞에 쌓은 걸음의 키와 같으면 한 걸음으로 합친다.
    std::size_t weight { 0 };  // 걸음이 쥔 바이트의 어림이다. 메시지 안을 볼 수 없어 앱이 알린다. 0이면 걸음 수만 센다.
};

struct undo_stack_limits
{
    std::size_t steps { undo_stack_default_steps };  // 0이면 제한이 없다
    std::size_t bytes { undo_stack_default_bytes };  // 0이면 제한이 없다
};

using undo_apply = std::function<void(const app_message& message)>;

// logic thread 전용이다. 스레드 안전하지 않다.
class undo_stack
{
public:
    explicit undo_stack(undo_stack_limits limits = {});
    bool push(undo_step step);  // redo를 비운다. 합쳐도 참이다. 메시지가 비었거나 재생 중이면 거짓이고 바뀌는 것이 없다.
    void begin(std::u8string label);  // begin과 end 사이의 push는 한 걸음이 된다. 중첩할 수 있다.
    bool end();  // 짝 없는 end는 거짓이다.
    // 한 걸음을 되돌리거나 다시 실행한다. 걸음 안의 메시지를 undo는 거꾸로, redo는 쌓은 차례로 apply에 넘긴다. apply가 비었거나 걸음이 없으면 거짓이다.
    bool undo(const undo_apply& apply);
    bool redo(const undo_apply& apply);
    [[nodiscard]] bool can_undo() const noexcept;
    [[nodiscard]] bool can_redo() const noexcept;
    [[nodiscard]] std::u8string_view undo_label() const noexcept;  // 다음에 되돌릴(다시 실행할) 걸음의 이름이다. 없으면 빈 글이다.
    [[nodiscard]] std::u8string_view redo_label() const noexcept;
    [[nodiscard]] std::size_t undo_count() const noexcept;
    [[nodiscard]] std::size_t redo_count() const noexcept;
    [[nodiscard]] std::size_t bytes() const noexcept;  // 되돌릴 수 있는 걸음의 weight 합이다. redo 쪽은 세지 않는다
    void break_merge() noexcept;  // 다음 push는 합치지 않는다
    void set_clean() noexcept;  // 지금 자리를 저장 지점으로 삼는다
    [[nodiscard]] bool clean() const noexcept;
    void clear() noexcept;  // 걸음을 모두 버린다. 빈 자리가 저장 지점이다
    void set_limits(undo_stack_limits limits);
};

// begin/end의 범위 짝이다. 복사·이동할 수 없다.
class undo_macro
{
public:
    undo_macro(undo_stack& stack, std::u8string label);
    ~undo_macro();
};

// include/luil/ui/undo_commands.h (commands.h를 include한다)
inline constexpr std::u8string_view undo_command_id { u8"edit.undo" };
inline constexpr std::u8string_view redo_command_id { u8"edit.redo" };

struct undo_command_state
{
    std::u8string undo_label {};  // 메뉴·팔레트에 보일 최종 글이다. 앱이 이름과 낱말을 이어 짓는다. 키 판정용 표에서는 비워도 된다.
    std::u8string redo_label {};
    bool can_undo { true };
    bool can_redo { true };
};

// { 실행 취소(Ctrl+Z), 다시 실행(Ctrl+Y, 추가로 Ctrl+Shift+Z) }다. 범위는 window이고 enabled는 can_*를 따른다.
[[nodiscard]] std::array<app_command, 2> make_undo_commands(undo_command_state state);
```

```cpp
// 앱의 handle (logic thread). 사용자 동작은 걸음을 쌓은 뒤 redo와 같은 메시지를 적용한다.
if (const auto* const discard { message.get<discard_requested>() }; discard != nullptr)
{
    const luil::app_message remove { remove_items_intent { keys } };
    history_.push({ .label = u8"변경 버리기", .undo = luil::app_message { restore_items_intent { removed } }, .redo = remove, .weight = bytes_of(removed) });
    apply(remove);  // 처음 실행과 다시 실행이 한 길이다
}
else if (message.get<undo_requested>() != nullptr)
    history_.undo([this](const luil::app_message& step) { apply(step); });
```

## 규칙

**걸음.**

- 걸음은 앱이 정한 메시지 쌍이다. stack은 메시지를 열어 보지 않는다. 되돌리면 `undo` 메시지를 `apply`로 받은 앱이 자기 `handle`의 길로 상태를 바꾼다. 상태는 handle에서만 바뀐다는 [app-message.md](concepts/app-message.md)의 규칙이 그대로 선다.
- **메시지는 절대 값이다.** 합친 걸음은 앞 걸음의 `undo`와 뒤 걸음의 `redo`만 남기므로, "다음 값으로 토글"이 아니라 "이 값으로 정함"을 담아야 중간 걸음이 없어도 맞다. 상태 스냅샷도 같은 길이다. `restore_intent { before }`와 `{ after }`를 담으면 되고, `app_message`가 payload를 공유해 걸음이 복사본을 따로 쥐지 않는다. 쥔 크기는 `weight`로 알린다. 역 메시지가 맞는지는 라이브러리가 검증할 수 없어 앱의 test가 "동작 → 되돌림 → 처음 상태"를 잠근다.

**재생 중에는 쌓지 않는다.** `undo`·`redo`가 `apply`를 부르는 동안 stack은 재생 중이다.

- 이때 `push`·`end`·`undo`·`redo`는 거짓을 돌려주고 `begin`·`set_clean`·`break_merge`·`clear`·`set_limits`는 아무 일도 하지 않는다. 질의는 되고, 위치는 `apply`를 부르기 전에 이미 옮겨 둔다. `apply`가 예외를 던져도 재생 표시는 풀리고 위치는 옮긴 채로 남는다.
- 앱이 재생 메시지를 사용자 동작과 같은 타입으로 만들었거나 기록하는 `handle`에 그대로 흘려도, 그 `handle`이 낸 `push`가 무시되어 redo가 지워지거나 걸음이 두 번 쌓이지 않는다. 메시지 목록을 돌려주는 길로는 막을 수 없다(결정 2).

**합치기.** 시간 창을 두지 않는다. 앱이 키로 말한다.

- `merge_key`가 비어 있지 않고 바로 앞에 쌓은 걸음의 키와 같으면 한 걸음이 된다. 앞 걸음의 `undo`, 뒤 걸음의 `redo`와 이름이 남고 `weight`는 둘 중 큰 쪽이다. 같은 키는 같은 대상을 절대 값으로 바꾸는 걸음끼리만 쓴다.
- 합치기는 push 바로 뒤의 push에만 이어진다. `undo`·`redo`·`set_clean`·`clear`·`break_merge`·`begin`이나 키 없는 push가 사이에 오면 끊긴다. 저장 지점에 서 있을 때도 합치지 않는다. 합치면 저장한 상태로 돌아갈 수 없다. 묶음 안의 push는 합치지 않는다.
- 시계를 두지 않는 까닭은 stack이 순수 값이라 test가 시각 없이 돌아야 하고, 사용자가 천천히 두 번 한 일과 빠르게 두 번 한 일을 시간이 가르면 체감이 우연에 달리기 때문이다. 한 번의 끌기가 끝나면 앱이 `break_merge()`를 부르거나 끌기 번호를 키에 넣는다.

**묶음.** `begin`과 `end` 사이의 `push`는 한 걸음이 된다.

- 중첩할 수 있고 바깥 `end`에서 확정한다. 이름은 바깥 `begin`의 것이다. 걸음 안에서 `undo`는 쌓은 반대 차례, `redo`는 쌓은 차례로 `apply`에 넘긴다. 빈 묶음은 걸음을 만들지 않는다.
- 묶음이 열린 동안 `can_undo`·`can_redo`는 거짓이고 `undo_label`·`redo_label`은 빈 글이며 `undo`·`redo`·`set_clean`은 아무 일도 하지 않는다. 묶음에 담긴 메시지는 앱이 이미 적용했으므로 그때 `clean()`도 거짓이다. `clear`만 열린 묶음까지 버린다. 확정은 redo를 비우고 합치기를 끊는다. 빈 묶음은 redo도 비우지 않는다.

**용량과 저장 지점.** 칸 기록의 규칙(`text_edit_history_limit`, `text_edit_history_byte_limit`)을 따른다.

- 쌓을 때마다 걸음 수가 `steps`를, `weight` 합이 `bytes`를 넘으면 가장 오래된 걸음부터 버린다. 가장 새 걸음은 상한보다 커도 남겨 한 번은 되돌린다. redo 쪽은 줄이지 않는다. 쌓는 순간 비워지기 때문이다. `weight`를 알리지 않은 걸음은 0으로 센다. `bytes()`는 되돌릴 쪽의 `weight` 합이고 `bytes` 상한이 견주는 값이다. `set_limits`로 상한을 줄이면 되돌릴 쪽만 줄고, `redo`로 돌아온 걸음도 되돌릴 쪽 상한에 맞춰 가장 오래된 걸음부터 다시 버린다.
- 저장 지점은 `set_clean`이 찍은 자리(되돌릴 수 있는 걸음 수)다. 처음과 `clear` 뒤는 저장 지점이다. `clean()`은 지금 자리가 저장 지점이면 참이라 앱이 "수정됨" 표시를 이것으로 낸다.
- 저장 지점이 버려진 redo 쪽에 있었거나 맨 아래 걸음이 상한으로 버려져 걸음 밖으로 나가면 저장 지점은 사라진다. `clean()`은 `set_clean`을 다시 부를 때까지 거짓이다.

**밖에서 상태가 바뀔 때.** 파일을 다시 열거나 자동 갱신이 상태를 바꾸면 걸음의 메시지가 가리킬 대상이 사라진다. 앱은 그때 `clear()`를 부른다. `text_edit_set_text`가 글을 밖에서 바꿀 때 칸 기록을 비우는 것과 같은 규칙이다.

**키 경로와 칸의 undo.**

- **키는 칸이 먼저다.** `text_target_of`가 대상을 주는 kind에 초점이 있으면 Ctrl+Z·Ctrl+Shift+Z·Ctrl+Y는 칸의 `text_edit_command::undo`·`redo`가 된다. 컨트롤러는 칸의 기록을 보지 않으므로 칸을 다 되돌린 뒤 한 번 더 눌러도 앱 stack으로 넘어가지 않는다.
- **읽기 전용 칸은 이 키를 넘긴다.** 읽기 전용 칸에는 되돌릴 기록이 없으므로 Ctrl+Z·Ctrl+Y를 삼키지 않고 앱 `on_key`로 넘긴다([text_area_element_tests.cpp](../tests/text_area_element_tests.cpp)의 읽기 전용 test가 그 넘김을 잠근다). 데모 작업대의 차이 보기가 그 칸이다. 단축키가 없는 모바일을 위해 앱은 단추나 메뉴로 같은 요청을 함께 낸다.
- **열린 메뉴 뒤로는 가지 않는다.** 메뉴(팔레트 포함)가 열려 있으면 메뉴가 갖지 않은 키는 초점 칸까지만 가고 앱 `on_key`에 닿지 않는다. 앱이 활성 범위를 `modal`로 `match_command`에 넘기면 window 범위의 실행 취소는 맞지 않는다(`modal`은 window로 물러서지 않는다). 열린 대화 상자 뒤의 문서가 되돌아가지 않는다.
- **메뉴·팔레트의 실행 취소는 초점과 상관없이 stack의 것이다.** 클릭은 키 경로를 타지 않는다. 초점 칸의 기록을 메뉴로 되돌리는 길은 만들지 않는다(결정 3).
- 칸 편집을 걸음으로 올릴지는 앱이 고른다. 확정 시점(blur, Enter)에 `restore_text_intent { before }`와 `{ after }`를 쌓을 수 있다. 되돌림이 칸의 글을 `text_edit_set_text`로 갈면 칸 기록은 비워진다.

**스레드와 명령표.**

- 단축키 판정(`on_key`)은 input thread의 정책이 하고, stack은 logic thread의 것이라 정책이 stack 상태를 읽을 수 없다([threading-model.md](concepts/threading-model.md)). 그래서 판정용 표는 정적이다. `make_undo_commands({})`는 두 명령을 모두 켠다. `match_command`가 꺼진 명령(`enabled == false`)을 건너뛰기 때문이다. 빈 stack에서 Ctrl+Z가 맞으면 앱의 handler가 거짓을 받고 끝난다.
- 메뉴·팔레트에 보이는 표만 logic thread가 stack 상태로 짓는다. 꺼진 명령은 꺼진 항목이고 `menu_item_from`이 실제 단축키를 단축키 열에 보인다. Ctrl+Z와 Ctrl+Shift+Z는 `match_command`가 수정자를 정확히 견주므로(`meta == false` 포함) 서로 맞지 않는다.

배율·테마·고대비·움직임 줄이기는 element와 그리기가 없어 닿지 않는다.

## 결정

**1. 걸음의 표현.** 걸음은 `app_message` 쌍이다. stack이 값으로 남아 복사와 시험이 싸고, 되돌림이 앱 `handle`의 길을 타서 로직이 두 벌이 되지 않는다. `std::function` 쌍은 람다가 앱 상태를 가리키는 참조를 쥐어 문서가 닫히면 허공을 가리킨다. 상태 스냅샷은 앱이 `restore_intent`로 같은 길에서 쓴다. 되돌림마다 메시지 타입을 앱이 정의하고, 역 메시지가 맞는지는 라이브러리가 검증하지 못한다.

**2. 되돌릴 메시지를 앱에 건네는 길.** `undo(apply)`·`redo(apply)`가 걸음 안의 메시지마다 `apply`를 부르고 함수를 저장하지 않는다. 부르는 동안 stack이 재생 중임을 알아 재진입을 막는다. 메시지 목록을 돌려주면 앱이 재생하는 동안을 stack이 몰라, 재생 메시지가 기록하는 `handle`을 탈 때 redo가 지워지는 것을 막을 수 없다.

**3. 칸 undo와의 관계.** 분리한다. 초점이 텍스트 칸이면 Ctrl+Z는 칸의 것이고 칸 밖이면 앱 stack의 것이다. 하나로 합치면 같은 키에 칸과 앱이 이중으로 반응하기 쉽고 IME 확정과 칸 기록의 정합이 걸린다. 칸 안의 편집은 앱 stack에 보이지 않으므로, 확정 시점에 걸음으로 올릴지는 앱이 고른다.

**4. 합치기와 묶음.** 병합 키(`merge_key`)의 비교와 중첩되는 `begin`/`end`로 한 걸음을 만든다. stack은 메시지를 읽지 않고 시계도 쥐지 않으며, 앱이 의도를 키로 말한다(`text_edit_group`과 같은 사상). 중첩을 허용하는 까닭은 한 동작이 다른 동작의 helper를 부르는 앱에서 묶음이 깨지지 않게 하려는 것이다. 같은 키는 절대 값이라는 약속이 앱에 있고, 끌기가 끝나면 앱이 끊는다.

**5. 용량과 저장 지점.** 걸음 수와 앱이 알리는 `weight` 합으로 상한을 두고, 저장 지점은 stack이 든다. 작은 걸음은 많이, 큰 걸음은 적게 남고 "수정됨" 표시가 합침과 버림을 따른다. 기본은 걸음 1000개·32MiB다. 칸(100개)보다 큰 것은 문서 단위로 더 깊이 되돌리기 때문이다. payload를 잴 수 없어 `weight`는 앱이 알리는 어림이다.

**6. 명령표 연결.** `undo_commands.h`의 `make_undo_commands`가 id·단축키 묶음·범위를 한곳에서 짓는다. `commands.h`가 아니라 따로 두어 `undo_stack.h`가 `menu_element.h`를 끌고 오지 않는다. 글은 앱이 최종 문자열로 주고, 비면 라이브러리 기본 이름("실행 취소"·"다시 실행")이다. "실행 취소: 체크"처럼 걸음 이름을 잇는 문장은 어순과 구분자가 라이브러리에 박히지 않도록 앱이 짓는다.

**7. 위치와 범위.** `include/luil/ui/`에 두고 logic thread 전용이다. `app_message.h`와 같은 층이라 의존이 한 방향이다. 문서·탭별 stack 묶음(`QUndoGroup`)은 두지 않는다. 앱이 stack을 여럿 들고 활성 하나의 상태로 `make_undo_commands`를 부르면 되고, 활성 전환은 앱이 짠다.

**8. 상한이 세는 쪽.** 되돌릴 쪽만 센다. `bytes()`와 상한이 견주는 값이 같고, 쌓는 순간 redo가 비어 규칙이 한 줄이다. `set_limits`로 줄일 때와 `redo`로 걸음이 돌아올 때도 되돌릴 쪽만 상한에 맞춘다. 방금 되돌린 걸음이 쥔 redo 쪽 메모리는 상한 밖이지만, 그 양은 되돌릴 쪽이 이미 지킨 상한을 넘지 않는다.

**9. 열린 묶음 중의 질의.** 묶음이 열려 있으면 `undo_label`·`redo_label`은 빈 글이고, 묶음에 메시지가 담겼으면 `clean()`은 거짓이다. `can_undo`·`can_redo`가 거짓인 때와 어긋나지 않고, 앱이 이미 적용한 상태를 저장한 자리로 오인하지 않는다. 빈 묶음 위에서는 `clean()`이 그대로다.

**10. 데모의 끌기 경계.** 데모는 표의 `resize_column_end`(열 경계를 놓음)가 낸 메시지로 `break_merge()`를 부른다. 병합 키는 열 이름 하나면 되고, 끌기 번호를 앱이 따로 세지 않는다.

## 플랫폼

**Win32.** 플랫폼 호출이 없다. `src/win32`는 고치지 않는다. Ctrl+Z는 `key_pressed_event`로 오고 명령표가 맞춘다.

**Android.** Java 소스는 0줄이고 JNI도 unsupported도 없다. 순수 C++ 값이라 `luil_core_tests`가 기기에서 그대로 돈다. 외장 키보드의 Ctrl+Z는 `android_input.cpp`가 문자 키를 단축키 수정자와 함께일 때만 키로 올려(135행) `key_z`가 된다. 하드웨어 키보드가 없으면 단축키가 없으므로 모바일의 노출(앱 바 단추, 텍스트 편집 메뉴)은 앱 몫이다. 텍스트 편집 메뉴(`src/host/text_edit_menu.cpp`)에는 되돌리기 항목이 없다. 칸의 기록은 칸의 것이다.

## 다른 기능과의 관계

- **기본 문구.** `undo_label`·`redo_label`이 비면 `make_undo_commands`가 [기본 문구](default-text-design.md)의 `undo_command_undo()`·`undo_command_redo()`를 쓴다. 판정용 표(`make_undo_commands({})`)는 id와 단축키만 판정에 쓰므로 글의 영향을 받지 않는다.
- **잉크 캔버스.** 획 되돌리기를 이 stack에 올릴 수 있다. 메시지는 절대 값 규칙과 합치기 키를 따른다.
- **서식 있는 글 편집.** 칸의 기록은 칸의 것이라(결정 3) 서식 되돌리기는 `text_edit_state`에 있고 이 stack과 따로 간다.
- **메뉴 막대.** 편집 메뉴는 `make_undo_commands`의 결과를 `menu_item_from`으로 짓는다.

## 확인

- [undo_stack_tests.cpp](../tests/undo_stack_tests.cpp)(core): 왕복 차례, 재생 중 재진입의 무시, 합치기가 끊기는 자리, 묶음의 중첩과 확정, 상한이 버리는 차례, 저장 지점의 소실, 명령 helper의 id·단축키·범위.
- [key_propagation_tests.cpp](../tests/key_propagation_tests.cpp): 텍스트 칸 초점의 Ctrl+Z는 칸의 명령 하나만 내고 정책의 `on_key`를 부르지 않는 것, 단추 초점의 Ctrl+Z는 정책이 받는 것, 읽기 전용 칸이 이 키를 앱으로 넘기는 것.
- [workbench_page_tests.cpp](../tests/workbench_page_tests.cpp)·[mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp): 데모의 동작을 되돌리면 처음 상태와 같은 것. 역 메시지가 맞는지는 라이브러리가 검증할 수 없어 앱의 test가 이렇게 잠근다.
- 데모의 되돌리기 단추는 `can_undo`·`can_redo`를 따라 꺼진다. 켜 둔 채 빈 동작을 내면 UIA Invoke가 오류로 끝나기 때문이다. 커밋은 행이 저장소로 넘어가 되돌림 메시지가 가리킬 대상이 사라지므로 `clear()`를 부른다.

## 범위 밖

- 칸의 기록을 메뉴·단추로 부르는 길과 칸의 되돌릴 수 있음을 snapshot에 싣는 일(결정 3).
- 문서·탭별 stack 묶음(`QUndoGroup`)과 걸음 목록 보기(`QUndoView`).
- 걸음의 직렬화와 저장, 시간 창 합치기, 걸음 사이의 상쇄, 역 메시지의 검증.
- 모바일의 되돌리기 노출(앱 바 단추, 텍스트 편집 메뉴 항목).

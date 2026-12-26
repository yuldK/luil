#pragma once

#include "luil/text/text_format.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace luil::text {
    // 한 줄 텍스트 박스의 편집 상태다.
    // `caret`과 `anchor`는 UTF-8 byte offset이며 항상 문자 경계에 붙는다.
    // 둘이 같으면선택이 없고, 다르면 그 사이가 선택 범위다.
    // 글꼴도 화면도 모르는 순수 모델이라 logic thread가 그대로 소유한다.
    // 실행 취소가 되돌리는 한 시점이다.
    struct text_edit_revision
    {
        std::u8string text {};
        std::size_t caret { 0 };
        std::size_t anchor { 0 };
        // 그 시점의 서식이다 (docs/rich-edit-design.md 결정 3). 끝에 두어 `{ text, caret, anchor }` 초기화가 그대로 읽힌다.
        //  - 같은 서식을 가리키는 시점은 포인터를 나눠 쥔다. 서식 없는 칸은 빈 포인터라 비용이 없다.
        std::shared_ptr<const text_format> format {};
    };

    // 연속된 편집을 한 덩어리로 묶는 기준이다.
    // 종류가 같고 caret이 이어지는 동안은 한 번의 실행 취소로 함께 되돌아간다
    //  - 글자마다 되돌리면 쓸 수 없다.
    enum class text_edit_group
    {
        // 다음 편집은 무조건 새 덩어리다 (caret 이동·선택 뒤).
        none,
        insert,
        erase,
        // 선택 대체·붙여넣기처럼 한 번에 크게 바뀌는 편집이다.
        // 절대 묶이지 않는다.
        replace,
    };

    // 실행 취소 기록의 상한이다.
    // 한 줄 칸이라 이 정도면 충분하다.
    inline constexpr std::size_t text_edit_history_limit { 100 };

    // 실행 취소·복구 기록이 함께 담는 글의 바이트 상한이다 (32 MiB).
    // 시점마다 글 전체를 복사하므로 개수 상한만으로는 20MB 문서가 기록에 2GB를 쥔다.
    //  - 개수 상한도 그대로 지킨다. 작은 글은 전처럼 100걸음을 남긴다.
    //  - 넘치면 가장 먼 과거부터, 그다음 가장 먼 미래부터 버린다.
    //  - 바로 앞뒤 한 걸음씩은 남긴다. 상한보다 큰 문서도 한 번은 되돌리고 다시 실행한다.
    inline constexpr std::size_t text_edit_history_byte_limit { std::size_t { 32 } * 1024 * 1024 };

    // 필터가 달리 담은 한 조각이다. `offset`과 `sent`는 받은 글의 자리와 길이, `kept`는 초안에 담은 길이다 (UTF-8 byte).
    struct text_edit_filtered_piece
    {
        std::size_t offset { 0 };
        std::size_t sent { 0 };
        std::size_t kept { 0 };
    };

    // 필터가 글을 다듬은 때의 두 글이다. 답을 받기 전의 IME는 다듬기 전의 글(`sent`)을 바탕으로 이어 친다.
    //  - 글자를 넣는 편집은 IME의 글을 모르므로 `sent`가 `draft`와 같고 `pieces`가 비어 있다. 다듬은 초안이라는 표시다.
    //  - 초안이 `draft` 그대로일 때만 `sent`가 그 초안의 바탕이다.
    //  - `pieces`는 앞에서부터 차례로 놓이고 겹치지 않는다. 그 밖의 글은 두 글에서 같다.
    struct text_edit_filtered_replacement
    {
        std::u8string sent {};
        std::u8string draft {};
        std::vector<text_edit_filtered_piece> pieces {};
        // 필터가 글자 수를 바꾸면 입력기의 선택도 초안과 다른 자리에 선다. 이어진 전체 교체는 받은 글의 자리로 견준다.
        std::size_t sent_caret { 0 };
        std::size_t sent_anchor { 0 };
    };

    struct text_edit_state
    {
        std::u8string text {};
        std::size_t caret { 0 };
        std::size_t anchor { 0 };
        // caret이 앞 글자 쪽에 붙는다 (affinity). 여러 줄 칸에서 넘겨 접은 자리의 caret을 윗줄 끝에 그린다.
        //  - offset 하나는 윗줄의 끝이자 아랫줄의 처음이다. 거짓이면 아랫줄의 처음이다.
        //  - `apply_text_edit`가 caret 놓기(`place_caret`)에서만 세우고 다른 모든 명령에서 지운다.
        bool caret_upstream { false };

        // 실행 취소·복구 기록.
        // 편집이 새 덩어리를 열 때 이전 시점을 undo에 쌓고 redo를 비운다.
        std::vector<text_edit_revision> undo {};
        std::vector<text_edit_revision> redo {};
        text_edit_group group { text_edit_group::none };
        // 마지막 편집이 끝난 caret 자리다.
        // 여기서 이어지는 같은 종류의 편집만 묶는다.
        std::size_t group_caret { 0 };
        // 비동기 IME 편집이 어디까지 적용됐는지 snapshot으로 되돌린다. undo 대상은 아니다.
        //  - 초안을 새로 대입하면(`draft = {}`) 번호도 0이 되어 끊긴다. 그래도 입력기는 앱의 글을 싣는다. 앞선 초안의 번호도
        //    0이었으면 앱이 처리한 것을 표로 알아 싣는다. Windows, Android, iOS는 조합하는 중이면 잠시 기다린 뒤에 싣고,
        //    macOS는 기다리지 않는다.
        //  - 보내고 비우는 칸은 `text_edit_set_text`로 비운다. 번호가 이어져 어디서나 곧바로 싣는다.
        std::uint64_t applied_sequence { 0 };
        // 글의 서식이다 (docs/rich-edit-design.md). 비면 서식 없는 글이고, 글을 바꾸는 함수가 옮기지 않는다.
        //  - 게시한 값은 고치지 않는다. 편집마다 새 값으로 바뀌므로 포인터가 같으면 서식도 같다 (`rich_text_presenter`가 기댄다).
        //  - 글을 바꾸는 함수가 바뀐 구간만큼 옮기고 실행 취소가 글과 함께 되돌린다.
        std::shared_ptr<const text_format> format {};
        // 다음에 넣는 글의 서식이다. 고른 구간 없이 누른 서식 명령이 세운다. 기록 대상이 아니다.
        //  - 넣은 글이 받고 나면 비운다. 글을 바꾸는 편집, caret 이동·놓기, 선택, 실행 취소, `text_edit_set_text`도 비운다.
        //  - IME 조합 중에 세우면 확정 글이 받는다 (조합 중의 글은 편집이 아니라 이 값을 지우지 않는다).
        std::optional<text_mark> typing_marks {};
        // 편집 뒤 같은 글로 되돌려도 그 전에 보낸 잘라내기 응답은 효력이 없다.
        // 같은 입력 대상의 글과 선택을 바꿀 때는 상태를 새로 대입하지 말고 text_edit_* 함수를 쓴다.
        //  - 1부터 센다. 0은 판본을 싣지 않은 뷰의 값이라 초안의 판본과 겹치지 않아야 한다 (`text_cut_snapshot::revision`).
        std::uint64_t edit_revision { 1 };
        // IME의 글을 필터가 다듬었으면 그 두 글이다. 새 구간만 다듬는 필터에서 `apply_text_edit`이 세우고 다음
        // 전체 교체에서 읽는다.
        // 다듬지 않았으면 비어 있다. undo 대상은 아니다.
        std::shared_ptr<const text_edit_filtered_replacement> filtered_replacement {};
    };

    enum class text_edit_motion
    {
        left,
        right,
        // 낱말 단위 이동이다 (Ctrl + ← / →).
        // 낱말 문자는 ASCII 영숫자와, ASCII 밖에서 문장 부호·공백이 아닌 글자다. 나머지는 구분자다.
        //  - 경로나 식별자의 `/`·`-`에서, CJK 글의 `。`·`、`·전각 공백에서 멈춘다.
        //  - UAX #29의 낱말 경계가 아니다. 띄어 쓰지 않는 한자·가나는 부호 사이가 한 덩어리다.
        //  - 더블 클릭(`text_edit_select_word`)과 낱말 지우기도 같은 규칙이다.
        word_left,
        word_right,
        line_start,
        line_end,
    };

    // interaction controller가 만들어 앱 logic으로 나르는 편집 명령의 어휘다.
    // 적용은 앱이 위의 text_edit_* 함수로 한다.
    enum class text_edit_command
    {
        // `text`를 넣는다.
        // 선택이 있으면 대체한다.
        insert,
        backspace,
        delete_forward,
        // Ctrl+Backspace·Ctrl+Delete다.
        // 선택이 없으면 낱말 하나를 지운다.
        delete_word_left,
        delete_word_right,
        // Ctrl+Z·Ctrl+Y(Ctrl+Shift+Z)다.
        // 한 덩어리씩 되돌리고 다시 실행한다.
        undo,
        redo,
        move_left,
        move_right,
        move_word_left,
        move_word_right,
        move_line_start,
        move_line_end,
        select_all,
        // `offset`이 가리키는 낱말을 고른다 (더블 클릭).
        select_word,
        // 선택을 지운다.
        // 클립보드 복사는 UI thread가 이미 했다.
        cut,
        // 글 전체를 비운다 (필터 지우기 버튼).
        clear,
        // IME 조합이 확정한 글 전체다.
        // `text`가 새 글, `offset`이 caret이며 한 번의 조합이 실행 취소 한 덩어리가 된다.
        replace_all,
        // `offset`으로 caret을 옮긴다.
        // `extend`면 드래그 중이라 anchor를 둔다.
        place_caret,
    };

    // 문자 하나를 UTF-8 조각으로 만든다.
    // BMP 밖(이모지 등)도 담기므로 4바이트까지 나온다.
    // surrogate 코드포인트와 `U+10FFFF` 초과는 빈 값이다.
    //  - 잘못된 UTF-8을 만들지 않는 것이 계약이다.
    [[nodiscard]] std::u8string text_edit_encode_utf8(char32_t character);

    [[nodiscard]] std::size_t text_edit_selection_begin(const text_edit_state& state) noexcept;
    [[nodiscard]] std::size_t text_edit_selection_end(const text_edit_state& state) noexcept;
    [[nodiscard]] bool text_edit_has_selection(const text_edit_state& state) noexcept;
    [[nodiscard]] std::u8string_view text_edit_selected_text(const text_edit_state& state) noexcept;

    // offset을 글 안의 문자 경계로 맞춘다.
    // 범위를 벗어나면 끝으로 자른다.
    [[nodiscard]] std::size_t text_edit_clamp_offset(std::u8string_view text, std::size_t offset) noexcept;

    // 선택이 있으면 지우고 caret을 그 자리에 둔다.
    // 실제로 지웠을 때만 true다.
    bool text_edit_erase_selection(text_edit_state& state);

    // 선택을 대체하며 넣는다.
    // 빈 조각은 아무 일도 하지 않는다.
    void text_edit_insert(text_edit_state& state, std::u8string_view text);

    // 선택이 있으면 선택을, 없으면 caret 앞뒤 문자 하나를 지운다.
    void text_edit_backspace(text_edit_state& state);
    void text_edit_delete_forward(text_edit_state& state);

    // Ctrl+Backspace·Ctrl+Delete다.
    // 선택이 있으면 선택을, 없으면 낱말 하나를 지운다.
    void text_edit_delete_word_left(text_edit_state& state);
    void text_edit_delete_word_right(text_edit_state& state);

    // 한 덩어리씩 되돌리고 다시 실행한다.
    // 기록이 없으면 아무 일도 하지 않으며, 실제로 바뀌었을 때만 true다.
    bool text_edit_undo(text_edit_state& state);
    bool text_edit_redo(text_edit_state& state);

    // `extend`면 anchor를 두고 caret만 옮겨 선택을 늘린다.
    // 아니면 선택을 접는다.
    //  - 선택이 있을 때 ←/→는 그 끝으로 접힌다.
    void text_edit_move(text_edit_state& state, text_edit_motion motion, bool extend);

    void text_edit_select_all(text_edit_state& state);

    // 그 자리의 낱말을 고른다 (더블 클릭).
    // 구분자 위면 그 구분자 덩어리를 고른다.
    void text_edit_select_word(text_edit_state& state, std::size_t offset);

    // 포인터가 가리킨 자리로 caret을 옮긴다.
    // `extend`면 드래그 중이라 anchor를 둔다.
    void text_edit_place_caret(text_edit_state& state, std::size_t offset, bool extend);

    // IME 조합이 확정한 글로 통째로 바꾼다.
    // 한 번의 조합이 실행 취소 한 덩어리가 된다
    //  - 조합 중의 중간 단계는 애초에 초안에 들어오지 않는다.
    //    caret은 `caret`에 놓이고 선택은 접힌다.
    void text_edit_replace_all(text_edit_state& state, std::u8string_view text, std::size_t caret);

    // 글을 밖에서 바꾼다.
    // caret·anchor는 범위 안 문자 경계로 되돌아가고,
    // 사용자의 편집이 아니므로 실행 취소 기록을 비운다. 서식과 다음 글자 서식도 비운다.
    void text_edit_set_text(text_edit_state& state, std::u8string_view text, bool caret_to_end);

    // 다음에 넣는 글이 받을 서식이다 (docs/rich-edit-design.md "넣은 글의 서식").
    //  - `typing_marks`가 있으면 그것, 선택이 있으면 고른 첫 글자의 서식, 아니면 caret 앞 글자의 서식이다.
    //    글 처음이나 줄 처음이면 뒤 글자의 서식이다.
    //  - 메뉴 체크와 도구 막대 단추의 켜짐(`rich_text_state_of`)이 넣을 글과 같은 답을 내려고 공개한다.
    [[nodiscard]] text_mark text_edit_typing_marks(const text_edit_state& state) noexcept;

    // 서식만 바꾸는 한 걸음이다. 실행 취소 한 덩어리이고 묶이지 않으며 redo를 비운다.
    //  - 같은 포인터나 같은 값이면 아무 일도 하지 않는다. 빈 포인터는 서식을 걷는다.
    void text_edit_set_format(text_edit_state& state, std::shared_ptr<const text_format> format);

    // 선택을 대체하며 서식 있는 조각을 넣는다 (서식 붙여넣기). 실행 취소 한 덩어리다.
    //  - 조각은 자기 서식을 그대로 가진다. 주변 서식을 이어받지 않고, 둘러싼 링크도 조각 위로 늘어나지 않는다.
    //  - `fragment`의 offset은 `text` 기준이다. 빈 조각은 아무 일도 하지 않는다.
    void text_edit_insert_formatted(text_edit_state& state, std::u8string_view text, const text_format& fragment);

    // 서식 있는 글을 밖에서 불러온다 (`text_edit_set_text`의 서식 짝). 실행 취소 기록을 비운다.
    //  - 서식은 글 크기로 자르고 불변식과 글자소 경계로 다듬는다. 빈 포인터면 서식 없는 글이다.
    void text_edit_set_formatted_text(text_edit_state& state, std::u8string_view text, std::shared_ptr<const text_format> format);
}

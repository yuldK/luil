#pragma once

#include "host/text_input_host.h"
#include "luil/text/text_edit.h"
#include "luil/ui/ui_element_id.h"
#include "luil/ui/ui_interaction.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// 입력기가 보는 글의 계산이다 (docs/concepts/text-input.md의 "macOS 입력기"). AppKit을 모르게 둔다 — core test로 돌린다.
namespace luil::macos {
    // 초점을 가진 텍스트 칸 하나다. 같은 대상(`text_input_target`)을 쓰는 다른 칸과 섞이지 않게 요소로 가른다.
    struct text_field
    {
        std::u8string surface {};
        ui_element_id element {};

        [[nodiscard]] bool operator==(const text_field&) const = default;
    };

    // 글 안의 구간이다 (UTF-8 byte, `end`는 뺀다).
    struct text_span
    {
        std::size_t begin { 0 };
        std::size_t end { 0 };

        [[nodiscard]] bool operator==(const text_span&) const noexcept = default;
    };

    // AppKit의 구간(`NSRange`, UTF-16)을 옮긴다. 글을 넘으면 nullopt다. "없음"(`NSNotFound`)은 글보다 커서 함께 걸린다.
    //  - 서로게이트 짝 가운데를 가리키는 끝은 그 글자 앞으로 간다.
    [[nodiscard]] std::optional<text_span> utf8_span(std::u8string_view text, std::size_t location, std::size_t length) noexcept;

    // `[begin, end)`를 `text`로 바꾼 문서다 (UTF-8 byte). caret은 넣은 글의 끝에 서고 선택은 없다. 글을 넘는 자리는 끝으로 자른다.
    [[nodiscard]] text_input_document replace_text(const text_input_document& document, std::size_t begin, std::size_t end, std::u8string_view text);

    // 서 있는 조합을 지금 초점 칸에서 이어 가는가. 거짓이면 그 칸의 글 위에 새로 세운다.
    //  - 대상이 같아도 요소가 다르면 다른 칸이다. 그대로 이으면 앞 칸의 글이 새 칸에 보인다.
    [[nodiscard]] bool continues_composition(text_input_target target, const text_field& field, text_input_target focused_target, const text_field& focused_field) noexcept;

    // 입력기가 준 글에서 그 칸에 넣을 부분이다. 한 줄 칸은 붙여넣기와 같은 규칙이다 (`single_line_paste_text`).
    [[nodiscard]] std::u8string_view fitting_text(const text_input_document& document, std::u8string_view text) noexcept;

    // 글 전체를 `document`로 바꾸는 편집이다. `base`는 바꾸기 전에 입력기가 본 글이다. 초안이 그 글이 아니면 앱의 글이 남는다
    // (`text_edit_request::base`).
    [[nodiscard]] text_edit_request replacement_request(text_input_target target, const text_input_document& base, const text_input_document& document, std::uint64_t sequence);

    // 새 tree를 본 host가 조합에 할 일이다 (`committed_shadow::settle`).
    enum class composition_step
    {
        keep,
        // 조합 글은 그대로 두고 앱의 글과 caret 위로 옮긴다. 앱의 글이 남고 조합 글은 그 caret에 선다.
        follow,
        // 앱이 글을 바꿨다. 조합 글을 버린다.
        discard,
    };

    struct composition_change
    {
        composition_step step { composition_step::keep };
        // `follow`면 조합의 새 바탕이다.
        text_input_document document {};
    };

    // 확정했지만 아직 tree에 실려 돌아오지 않은 글이다.
    //  - 확정 편집은 logic thread를 거쳐 돌아온다. 입력기는 앞 음절의 확정과 다음 음절의 조합을 한 키에 이어서 보내므로, 그 사이의
    //    확정 글(tree)에는 방금 친 음절이 없다. 그 글 위에 조합을 세우면 앞 음절이 화면에서 사라진다.
    //  - host는 조합의 바탕이 이 글과 달라지면 앱이 글을 바꾼 것으로 보고 조합을 버린다. 그래서 늦게 돌아온 자기 입력을 앱의
    //    변경으로 답하지 않아야 한다. 답을 읽는 규칙은 Windows의 입력기 연결과 같다 (docs/concepts/text-input.md).
    //  - Enter, 화살표, 붙여넣기처럼 결과를 미리 알 수 없는 입력은 그림자에 넣지 않고 그 답이 어느 tree까지에 실리는지만 안다.
    //    답이 오기 전에 시작한 조합은 버리지 않고 답을 따라 옮긴다 (`settle`). 글자는 그림자에 넣고, 앱이 늦거나 거를 때를
    //    위해 답도 같은 길로 기다린다.
    //  - 앱이 어디까지 처리했는지는 앱 메시지의 표로 안다 (`app_host::post_app_message_ticketed`, `acquired_tree_ticket`). 앱의
    //    협조가 필요 없다. 0은 표가 없다는 뜻이고, 그때는 번호와 시간만으로 가린다.
    class committed_shadow
    {
    public:
        // 편집의 답이 돌아오기를 기다리는 한도다.
        //  - 표를 아는 편집은 앱이 처리했는데 답이 없으면 한도를 기다리지 않고 놓는다 (`settle`). 번호를 옮기지 않거나 편집을
        //    버리는 앱에서도 옛 그림자가 남지 않는다. 처리하기 전에는 tree의 글이 그대로인 동안 한도를 넘겨도 기다린다. 놓은
        //    편집의 답을 뒤늦게 받는 한도도 이만큼이다.
        //  - 표를 모르면 번호와 글로만 가린다. tree의 글과 번호가 보낼 때 그대로면 아직 처리하지 않은 것이라 한도를 넘겨도
        //    기다린다. 번호가 0이면 새로 지은 초안과 구별되지 않아 한도를 지킨다.
        static constexpr std::chrono::milliseconds acknowledge_wait { 500 };
        // 번호 없는 글자(`note_typed`)만 남았을 때의 한도다. 앱이 버린 글자에는 답이 없어 짧게 둔다. 그 글자 위에 선 조합이 있으면
        // 글이 바뀔 때까지 기다린다.
        static constexpr std::chrono::milliseconds typed_wait { 100 };

        // 확정 편집 하나를 보낸다. `document`는 그 편집을 적용한 글이다. 편집에 달 번호(`text_edit_request::sequence`)를 돌려준다.
        //  - `committed`는 보내기 전에 본 그 칸의 tree의 글이다. 모르면(초점이 이미 떠났다) 비운다.
        //  - `base`는 편집이 딛고 선 글이다 (`resolve`가 답했던 글). 아직 돌아오지 않은 글자 위에 섰으면 그 글자의 답도 이어 기다린다.
        [[nodiscard]] std::uint64_t record(const text_field& field, text_input_document document, std::chrono::steady_clock::time_point now, const text_input_document& committed = {}, std::optional<std::u8string_view> base = std::nullopt);
        // 조합을 거치지 않고 글자 경로로 보내는 글자다 (조합을 끝낸 Space, 영문, Backspace). `committed`는 보내기 전에 본 tree의 글이다.
        //  - 그 글자도 늦게 돌아온다. 그림자에 먼저 넣지 않으면 그 사이에 시작한 조합이 글자가 없는 글 위에 선다.
        void note_typed(const text_field& field, char32_t character, const text_input_document& committed, std::chrono::steady_clock::time_point now);
        // `record`가 번호를 준 편집을 앱 메시지로 보냈다. `ticket`은 그 메시지의 표다.
        void note_sent(std::uint64_t sequence, std::uint64_t ticket);
        // 글자가 아닌 키를 tree로 보낸다 (Enter, 화살표, 단축키). 보내기 전에 부른다. `key`는 키에 단 표다 (`key_pressed_event::report_ticket`).
        void note_key(const text_field& field, std::uint64_t key, std::chrono::steady_clock::time_point now);
        // input thread가 그 키를 처리했다. 키가 낸 앱 메시지는 이미 앱의 inbox에 있다.
        //  - 참이면 답이 어디까지 실리는지 알 표가 아직 없다. 조합이 이미 서 있으면 host는 조합 표시를 다시 보내 그 표를 준다
        //    (`note_message`). 보내지 않으면 다음 조합 표시까지 앱의 변경을 키의 답으로 읽는다.
        [[nodiscard]] bool note_key_report(std::uint64_t key) noexcept;
        // host가 그 칸에 번호 없는 편집을 직접 보냈다 (붙여넣기, 잘라내기). 표가 0이면 보내지 못한 것이라 기다리지 않는다.
        void note_unnumbered(const text_field& field, std::uint64_t ticket);
        // host가 조합 표시를 앱 메시지로 보냈다. 앞서 처리된 키의 메시지는 모두 이 표보다 앞이다.
        void note_message(std::uint64_t ticket) noexcept;
        // 새 tree를 봤다. 조합을 어떻게 할지 답한다. `handled`는 `committed`를 실은 tree가 처리한 앱 메시지의 표다.
        //  - `base`는 그 칸에서 조합 중이면 조합의 바탕이다. 조합이 없어도 부른다. 키의 답이 온 것을 여기서 안다.
        //  - 글이 바탕과 다르면 앱이 바꾼 것이라 버린다. 다만 앞서 누른 키의 답이 아직이면 그 답으로 보고 따라간다.
        //  - 앱이 처리하고도 답하지 않은 편집은 여기서 놓는다 (`draft = {}`로 비운 칸, 편집을 버렸거나 받아 두고 나중에 적용하는 앱).
        //    그 편집 위에 선 조합은 앱의 글을 따라간다. 뒤늦게 온 답도 따라간다.
        //  - `follow`를 받은 host는 조합 표시를 다시 보낸다. 바뀐 것이 없는 `follow`도 있다 (표를 한 번 더 받으려는 것이다).
        //  - caret만 옮겨졌으면 따라간다. 확정 글은 앱의 caret에 들어가므로, 옛 자리에 두면 그림자가 앱의 글과 어긋난다.
        [[nodiscard]] composition_change settle(const text_field& field, const text_input_document* base, const text_input_document& committed, std::uint64_t handled, std::chrono::steady_clock::time_point now);
        // 입력기가 볼 글이다. 그 칸으로 보낸 입력이 돌아오지 않았으면 그림자, 아니면 `committed`(tree의 글)다.
        //  - 읽기 전용 칸은 늘 `committed`다. 그 칸으로 가는 편집은 버려진다.
        //  - `base`는 그 칸에서 조합 중이면 조합의 바탕이다. 앱이 글을 바꾸지 않은 동안은 바탕과 같은 글을 답한다. 기한이 지난 글자를
        //    빼고 선 조합에 그 글자를 되살려 답하면, 앱이 바꾸지 않은 글을 바꾼 것으로 읽게 된다.
        [[nodiscard]] text_input_document resolve(const text_field& field, text_input_document committed, std::chrono::steady_clock::time_point now, std::optional<std::u8string_view> base = std::nullopt) const;

    private:
        // 앱의 글 위에 다시 얹을 수 있는 변경이다 (`insert`, `backspace`, `delete_word_left`).
        struct change
        {
            text::text_edit_command command { text::text_edit_command::insert };
            std::u8string text {};
            // 한도를 넘어 하나로 합친 글자의 수다 (`note_typed`).
            std::size_t count { 1 };
        };
        struct sent_input
        {
            // 번호 없는 글자는 0이다.
            std::uint64_t sequence { 0 };
            // 그 입력까지 적용한 글이다.
            std::u8string text {};
            // 그 편집을 실은 앱 메시지의 표다. 모르면 0이다.
            std::uint64_t ticket { 0 };
            // 그 입력이 한 일이다. 정한 구간을 바꾼 편집은 그 글에서만 듣고 다른 글에 얹을 수 없어 비운다.
            std::optional<change> edit {};
        };
        // 결과를 미리 알 수 없는 입력의 답을 기다리는 칸이다. 여럿이 겹치면 마지막 것만 든다.
        struct unanswered_key
        {
            text_field field {};
            // input thread의 처리를 기다리는 키다. 지났으면 0이다.
            std::uint64_t key { 0 };
            // 이 표까지 처리한 tree에는 답이 실려 있다. 아직 모르면 0이다.
            std::uint64_t message { 0 };
            // 알림이나 표를 기다리는 한도다. 입력 inbox가 버린 키에는 알림이 없고, 조합 표시를 앱 메시지로 옮기지 않는 정책에서는
            // 표가 오지 않는다. 표를 받은 뒤에는 보지 않는다 — 그 표는 앱이 처리하면 반드시 돌아온다.
            std::chrono::steady_clock::time_point deadline {};
            // 글자도 쳤다. 글자에는 알림이 없어 조합 표시가 앱 inbox에 먼저 들 수 있다. 답이 온 뒤 표를 한 번 더 받는다.
            bool typed { false };
        };
        struct pending_input
        {
            text_field field {};
            // 보낸 입력을 모두 적용한 글이다.
            text_input_document document {};
            std::vector<sent_input> inputs {};
            // `inputs`를 보내기 전에 본 tree의 글과 번호다.
            std::u8string seen_text {};
            std::uint64_t seen_sequence { 0 };
            // 앞선 편집을 놓은 뒤에 답할 입력이다. 놓은 편집은 뒤늦게 적용될 수도, 영영 안 될 수도 있다. 답으로 온 글에 놓은 편집이
            // 들었을 수 있다 (`explains`).
            bool uneven { false };
            std::chrono::steady_clock::time_point deadline {};
            std::chrono::steady_clock::time_point typed_deadline {};
        };
        // 답을 더 기다리지 않기로 하고 놓은 편집들이다.
        //  - 온 답은 덜어 낸다. 같은 번호를 단 채 또 바뀐 글은 앱이 바꾼 것이다.
        struct released_wait
        {
            text_field field {};
            // 번호는 커지기만 하므로 처음과 끝만 든다.
            std::uint64_t first { 0 };
            std::uint64_t last { 0 };
            // 이 편집들이 실리지 않은 앱의 글이다. 새 tree마다 바꾼다.
            text_input_document ground {};
            // 번호를 돌려주지 않는 앱의 뒤늦은 답은 글로 안다 (`take_late_answer`). 확정마다 비우는 칸에서 끝없이 쌓지 않게 오래된
            // 것부터 버린다.
            std::vector<sent_input> inputs {};
            std::chrono::steady_clock::time_point deadline {};
        };
        struct progress
        {
            // tree에 실려 돌아온 입력의 수다.
            std::size_t answered { 0 };
            // 나머지의 답을 아직 기다리는가다.
            bool waiting { false };
        };

        [[nodiscard]] progress progress_of(const text_field& field, const text_input_document& committed, std::chrono::steady_clock::time_point now, std::optional<std::u8string_view> base) const;
        // 그 칸의 기다림을 잇거나 새로 연다.
        [[nodiscard]] pending_input& open(const text_field& field, const text_input_document& committed, std::chrono::steady_clock::time_point now, std::optional<std::u8string_view> base);
        [[nodiscard]] bool awaiting_key(const text_field& field) const;
        // `edit`을 `document`에 얹는다. 앱이 하는 것과 같은 함수로 고친다.
        static void apply(text_input_document& document, const change& edit);
        // `before`를 본 입력기가 `base`를 `document`로 바꾼 것이 caret(선택)에 글을 넣은 것이면 그 변경이다.
        [[nodiscard]] static std::optional<change> inserted(const text_input_document& before, std::u8string_view base, const text_input_document& document);
        // 새 tree로 기다림을 옮긴다. 글이 조합의 바탕과 달라진 까닭이 앱의 변경이 아니면 참이다. 한 tree에 여러 번 불러도 된다.
        [[nodiscard]] bool advance(const text_field& field, const text_input_document& committed, std::chrono::steady_clock::time_point now, std::optional<std::u8string_view> base);
        // 놓은 편집의 답이 한도 안에 뒤늦게 왔으면 덜어 내고 참이다.
        [[nodiscard]] bool take_late_answer(const text_field& field, const text_input_document& committed, std::chrono::steady_clock::time_point now);
        // 답이 온 기다림을 비우고, 답이 오지 않을 편집을 놓는다.
        [[nodiscard]] bool advance_pending(const text_field& field, const text_input_document& committed, std::chrono::steady_clock::time_point now, std::optional<std::u8string_view> base, bool late);
        // `inputs`의 앞 `answered`개의 답으로 온 글이 그 입력과 놓은 편집만으로 설명되는가다.
        [[nodiscard]] bool explains(const text_input_document& committed, std::size_t answered) const;
        // 번호를 돌려주지 않는 앱이 놓은 편집을 모두 적용하고 이어서 적용한 `inputs`의 수다. 온 글이 그 글이 아니면 0이다.
        //  - 놓은 것에 남기면 이미 온 편집을 다음 늦은 답에 한 번 더 얹어, 그 답을 앱이 바꾼 글로 읽는다.
        [[nodiscard]] std::size_t landed_with_released(const text_input_document& committed, std::chrono::steady_clock::time_point now) const;
        // 기다리던 편집을 놓은 것으로 적는다. 모두 번호가 있고 하나는 넘는다.
        void release(std::span<const sent_input> edits, const text_input_document& committed, std::chrono::steady_clock::time_point now);
        // 처리된 `inputs`의 앞 `count`개를 덜어 내기 전에 부른다. 답을 모르는 입력과 함께 처리돼 답을 보지 못한 편집을 놓은 것으로 적는다.
        //  - 앱이 편집을 받아 두고 나중에 적용하면 그 입력의 답보다 늦게 온다. 적어 두어야 앱이 바꾼 글과 갈린다.
        void release_unanswered(std::size_t count, const text_input_document& committed, std::chrono::steady_clock::time_point now);
        // `inputs`의 앞 `done`개를 덜어 내고 나머지를 `committed` 위에 다시 얹는다.
        void rebase(std::size_t done, const text_input_document& committed);
        // 놓은 편집의 답을 아직 받는가다.
        [[nodiscard]] bool accepts_late_answer(const text_field& field, std::chrono::steady_clock::time_point now) const;

        std::optional<pending_input> pending_ {};
        std::optional<unanswered_key> key_ {};
        std::optional<released_wait> released_ {};
        // 마지막으로 본 tree가 처리한 앱 메시지의 표다.
        std::uint64_t handled_ { 0 };
        std::uint64_t sequence_ { 0 };
    };
}

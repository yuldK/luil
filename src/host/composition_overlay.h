#pragma once

#include "host/text_input_host.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace luil {
    // 답을 더 기다리지 않기로 하고 놓은 편집들의 번호다. 번호는 커지기만 하므로 처음과 끝만 든다.
    //  - 앱이 초안을 새로 지으면 앞서 보낸 편집을 놓는다. 앱은 그 편집도 새 초안에서 마저 처리해 번호를 뒤늦게 돌려준다. 그것을
    //    또 다른 초안으로 읽으면 그 뒤에 보낸 편집의 기다림까지 놓아 이어 친 음절을 버린다.
    class released_edits
    {
    public:
        void add(const std::uint64_t sequence) noexcept
        {
            if (sequence == 0)
                return;
            if (first_ == 0 || first_ > last_)
                first_ = sequence;
            last_ = sequence;
        }

        // `sequence`가 놓은 편집의 늦은 답이면 거기까지 덜어 내고 참이다.
        [[nodiscard]] bool take(const std::uint64_t sequence) noexcept
        {
            if (first_ == 0 || sequence < first_ || sequence > last_)
                return false;
            first_ = sequence + 1;
            return true;
        }

        // 초점이 다른 칸으로 갔다.
        void clear() noexcept
        {
            first_ = 0;
            last_ = 0;
        }

    private:
        std::uint64_t first_ { 0 };
        std::uint64_t last_ { 0 };
    };

    // 입력기의 문서와 앱의 글이 갈려 있는 동안, 조합을 앱의 글 위에 얹는 순수 층이다 (docs/concepts/text-input.md).
    //
    // 입력기가 먹지 않은 키(Enter, 붙여넣기, 화살표, 실행 취소)는 input thread와 앱을 거쳐 늦게 글을 바꾼다. 결과를 미리 알 수
    // 없으므로, 그 답이 오기 전에 시작한 조합의 바탕은 앱의 글과 달라진다. 살아 있는 조합 밑의 입력기 문서는 바꿀 수 없다.
    // 그래서 입력기의 문서는 그대로 두고, 화면에 보일 조합 글과 확정만 앱의 글 위에 짓는다.
    //  - 확정은 바탕 없는 `insert`로 보낸다. 앱의 글을 덮지 않고 앱의 caret에 들어간다.
    //  - 답이 왔는지는 표로 안다. 키를 input thread가 처리했다는 알림이 오면 그 키의 메시지는 이미 앱의 inbox에 있다. 그때까지
    //    접수된 표를 모두 처리한 tree에는 키의 결과가 실려 있다.
    //  - 답을 기다리는 동안 앱의 글이 바뀌면 조합을 그 위로 옮긴다. 기다리는 것이 없을 때 바뀌면 앱이 바꾼 것이라 조합을 버린다.
    //  - 이미 있는 글을 바꾸는 조합(재변환)은 옮기지 않는다. 그 사이 글이 바뀌거나, 고른 글을 바꾸는데 그 선택이 풀리면 버린다.
    // 입력기 API도 host도 모른다. 부르는 쪽(TSF의 text store, 모바일의 `ime_session`)이 문서를 넘기고 결과를 옮긴다.
    class composition_overlay
    {
    public:
        using clock = std::chrono::steady_clock;

        // 키를 처리했다는 알림이 오지 않을 때와, 앱이 메시지를 처리하고도 편집의 번호를 돌려주지 않을 때 기다리는 한도다.
        //  - 앱이 메시지를 처리하지 못한 동안에는 한도가 없다. 그동안의 앱의 글은 옛것이다.
        //  - 번호가 0인 초안은 처리하고 새로 지어도 번호가 그대로다. 조합이 없으면 편집을 곧바로 놓고 앱의 글을 싣는다. 앱이 편집을
        //    미뤄 적용하는 것일 수도 있어, 한도까지는 갈림을 두고 뒤늦은 번호나 글을 그 편집의 답으로 받는다.
        //  - 답을 모르는 입력과 함께 처리된 편집도 놓고 뒤늦은 답만 받는다. 그 입력이 글을 바꾼 것일 수 있다.
        static constexpr std::chrono::milliseconds answer_wait { 500 };

        // 앱에 보냈고 아직 앱의 글에서 확인하지 못한 변경 하나다.
        struct change
        {
            enum class action
            {
                insert,
                backspace,
                delete_word_left,
                // 글 전체를 바꾼다. 글이 `base`와 같을 때만 듣는다 (`text_edit_request::base`).
                replace,
            };

            action kind { action::insert };
            std::u8string text {};
            std::size_t caret { 0 };
            std::size_t anchor { 0 };
            std::shared_ptr<const std::u8string> base {};
            // 편집의 번호다. 창의 글자 경로로 간 글자는 0이다.
            std::uint64_t sequence { 0 };
            // 이 표까지 처리한 tree에는 이 변경이 처리돼 있다. 아직 모르면 `unknown_ticket`이다.
            std::uint64_t ticket { 0 };
            // 글자를 실은 입력의 표다 (`character_typed_event::report_ticket`). 편집은 0이다.
            std::uint64_t input { 0 };
            // 앱이 처리한 것을 처음 본 때다. 편집에만 적는다. 답이 오면 편집을 지우므로, 남아 있으면 아직 답하지 않은 것이다.
            std::optional<clock::time_point> handled_at {};
            // 한도를 넘어 하나로 합친 글자의 수다. `ticket`과 `input`은 그 마지막 글자의 것이다.
            std::size_t count { 1 };
        };

        static constexpr std::uint64_t unknown_ticket { std::numeric_limits<std::uint64_t>::max() };

        // `follow`의 답이다.
        enum class step
        {
            // 할 일이 없다.
            keep,
            // 조합이 설 글이 바뀌었다. 조합 표시를 다시 보낸다.
            redraw,
            // 앱이 글을 바꿨다. 조합을 버리고 입력기에 `ground()`를 싣는다 (`loaded`).
            discard,
            // 조합이 없다. 입력기에 `ground()`를 싣는다 (`loaded`). `active()`가 거짓이면 갈림이 끝났다.
            load,
        };

        // 조합 글을 앱의 글 위에 얹은 문서다.
        struct placement
        {
            text_input_document document {};
            // 입력기 문서의 offset을 이 문서의 조합 안의 offset으로 옮긴다. 조합 밖이면 가까운 끝이다.
            [[nodiscard]] std::size_t map(std::size_t offset) const noexcept;

            std::size_t source { 0 };
            std::size_t target { 0 };
            std::size_t length { 0 };
        };

        [[nodiscard]] bool active() const noexcept
        {
            return active_;
        }

        // 답을 모르는 입력이 남았는가다.
        [[nodiscard]] bool awaiting_input() const noexcept
        {
            return awaiting_;
        }

        // 갈림을 시작한다. 이미 시작했으면 아무 일도 없다.
        //  - `app`은 앱의 확정 글, `rest`는 조합을 뺀 입력기의 문서, `sent`는 답을 기다리는 편집이다.
        void begin(const text_input_document& app, const text_input_document& rest, std::vector<change> sent);
        void end() noexcept;

        // 결과를 모르는 입력을 보냈다. `ticket`은 그 입력에 단 표다.
        void note_input(std::uint64_t ticket, clock::time_point now) noexcept;
        // 창의 글자 경로로 간 글자다. 하는 일을 알므로 앱의 글에 미리 얹는다. `rest`는 그 글자까지 넣은 입력기의 문서다.
        void note_character(char32_t character, std::uint64_t ticket, const text_input_document& rest);
        // input thread가 `ticket`까지의 입력을 처리했다. `posted`는 지금까지 앱 inbox가 받은 마지막 표다.
        void note_report(std::uint64_t ticket, std::uint64_t posted) noexcept;
        // UI thread가 글을 바꾸는 메시지를 앱에 곧바로 보냈다 (붙여넣기). `posted`는 그 메시지까지의 표다.
        void note_posted(std::uint64_t posted) noexcept;

        // 앱의 글을 다시 보았다. `handled`는 그 글을 실은 tree가 처리한 표, `posted`는 앱 inbox가 받은 마지막 표다.
        //  - `shown`은 조합을 담은 입력기의 문서다. 조합이 없으면 비운다. `written`은 `place`의 것과 같다.
        [[nodiscard]] step follow(const text_input_document& committed, std::uint64_t handled, std::uint64_t posted, clock::time_point now, const text_input_document* shown, bool written = true);
        // 조합이 설 앱의 글이다. 보냈고 아직 돌아오지 않은 변경까지 얹혀 있다.
        [[nodiscard]] const text_input_document& ground() const noexcept
        {
            return ground_;
        }
        // 입력기에 `ground()`를 실었다.
        void loaded();

        // `place`와 `commit`의 `written`은 입력기가 caret이나 고른 글 자리에 새 글을 썼는가다. 문서만으로는 갈리지 않아 부르는 쪽이
        // 안다. 거짓인 것을 참으로 넘기면 앱의 caret에 글이 한 번 더 들어간다.
        //  - 조합만 시작했거나 선택만 옮겼으면 거짓이다. 고른 글과 같은 글을 다시 친 것은 참이다.
        //  - 고른 글을 재변환했으면 거짓이다. 바꾼 글은 그 글이 있던 자리에만 들어간다.

        // 조합을 담은 입력기의 문서를 앱의 글 위에 얹는다. 옮길 수 없는 조합(재변환)이면 nullopt다.
        //  - 쓴 글이 없으면 앱의 글 그대로다. 조합의 자리는 고른 글이 앱에도 골라져 있으면 그 글이고, 아니면 앱의 caret이다.
        [[nodiscard]] std::optional<placement> place(const text_input_document& shown, bool written = true) const;
        // 입력기 문서의 구간 [begin, end)가 `placed`의 문서에서 있는 자리다. `placed`는 `place(shown)`의 답이다.
        //  - 조합 밖의 글은 앱의 글에서 같은 글자를 찾는다. 키의 답이 조합의 앞뒤를 바꾸었을 수 있다.
        //  - 앱에 없는 글이나 앱에서 차례가 뒤집힌 구간은 조합의 가까운 끝으로 답한다. 대신 보일 자리가 없다.
        [[nodiscard]] std::pair<std::size_t, std::size_t> locate(const placement& placed, const text_input_document& shown, std::size_t begin, std::size_t end) const;
        // 입력기가 확정한 문서를 앱에 보낼 편집으로 옮긴다. 보낼 것이 없으면 nullopt다. `target`은 부르는 쪽이 채운다.
        //  - 보낸 뒤 `note_sent`로 그 메시지까지의 표를 알린다.
        [[nodiscard]] std::optional<text_edit_request> commit(const text_input_document& shown, std::uint64_t sequence, bool written = true, std::optional<text::text_change> replacement = std::nullopt);
        void note_sent(std::uint64_t posted) noexcept;

        // 한도로 끝나는 기다림의 끝이다. host는 늦어도 이때 `follow`를 다시 부른다. 없으면 nullopt다.
        [[nodiscard]] std::optional<clock::time_point> deadline() const noexcept;

    private:
        // `shown`에서 고른 구간을 대신한 글이다. 다른 곳까지 바꿨으면 nullopt다.
        [[nodiscard]] std::optional<std::u8string_view> inserted(const text_input_document& shown) const noexcept;
        // 앱이 처리한 것이 확실한 앞쪽 변경의 수다. `idle`은 조합이 없는가다. `late`는 바뀐 글이 앱의 것이 아니라 보낸 편집의 답이면 참이 된다.
        [[nodiscard]] std::size_t answered(const text_input_document& committed, std::uint64_t handled, bool guessing, bool idle, clock::time_point now, bool& late);
        // 합친 글자의 앞부분만 돌아왔으면 그만큼을 던다. `before`는 그 글자들 앞의 글이다.
        void take_landed_characters(text_input_document before, const text_input_document& committed);
        // `from`에 보낸 변경을 앞에서부터 얹어 돌아온 글과 같아지는 가장 큰 수다. 앞의 `known`개는 이미 든 것으로 안다. 없으면 nullopt다.
        //  - `first`개는 앱이 버린 것으로 보고 얹지 않는다.
        //  - 표나 번호로는 모르지만 글에 이미 들어 있는 변경까지 센다. 번호를 돌려주지 않는 앱은 여러 편집을 한꺼번에 답할 수 있다.
        [[nodiscard]] std::optional<std::size_t> landed(text_input_document from, const text_input_document& committed, std::uint64_t handled, std::size_t first, std::size_t known) const;

        bool active_ { false };
        // 결과를 모르는 입력의 답을 기다린다. 마지막 입력 하나만 든다. 그 답이 오면 앞의 것도 모두 왔다.
        bool awaiting_ { false };
        std::uint64_t input_ { 0 };
        // 이 표까지 처리한 tree에 그 입력의 결과가 실린다. 알림이 오기 전에는 `unknown_ticket`이다.
        std::uint64_t input_ticket_ { 0 };
        clock::time_point report_deadline_ {};

        // 조합을 뺀 입력기의 문서다. 조합 중에는 바뀌지 않는다.
        text_input_document rest_ {};
        // 앱에서 마지막으로 본 확정 글과, 거기에 `sent_`를 얹은 글이다.
        text_input_document app_ {};
        text_input_document ground_ {};
        std::vector<change> sent_ {};
        std::uint64_t seen_sequence_ { 0 };
        // 처리된 것으로 보고 놓은 편집의 마지막 번호다. 앱이 뒤늦게 그 번호를 돌려주면 앱이 바꾼 글이 아니라 그 답이다.
        std::uint64_t released_ { 0 };
        // 한도 전에 놓은 편집이다. 저마다 처리한 때부터 한도까지 뒤늦은 답을 받는다. 남은 동안에는 갈림을 끝내지 않는다.
        //  - 번호를 돌려주지 않는 앱의 답은 글로만 알아볼 수 있어 편집을 든다.
        std::vector<change> late_edits_ {};
    };
}

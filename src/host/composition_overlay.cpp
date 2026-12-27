#include "host/composition_overlay.h"

#include "luil/text/text_edit.h"

#include <algorithm>
#include <utility>

namespace luil {
    namespace {
        // 답하지 않은 글자를 하나씩 드는 한도다. 멈춘 앱에 키를 눌러 두어도 끝없이 쌓지 않는다. 넘친 글자는 앞의 것과 합친다.
        constexpr std::size_t character_limit { 32 };

        [[nodiscard]] bool same_place(const text_input_document& left, const text_input_document& right) noexcept
        {
            return left.text == right.text && left.caret == right.caret && left.anchor == right.anchor;
        }

        // `offset`이 글자의 가운데면 그 글자의 처음이다.
        [[nodiscard]] std::size_t character_start(const std::u8string_view text, std::size_t offset) noexcept
        {
            while (offset > 0 && offset < text.size() && (static_cast<unsigned int>(text[offset]) & 0xC0u) == 0x80u)
                --offset;
            return offset;
        }

        // 앱이 하는 것과 같은 함수로 변경을 얹는다.
        void apply(text_input_document& document, const composition_overlay::change& change)
        {
            using action = composition_overlay::change::action;
            if (change.kind == action::replace)
            {
                if (change.base != nullptr && document.text != *change.base)
                    return;
                document.text = change.text;
                document.caret = change.caret;
                document.anchor = change.anchor;
                return;
            }
            text::text_edit_state draft {};
            draft.text = std::move(document.text);
            draft.caret = document.caret;
            draft.anchor = document.anchor;
            if (change.kind == action::insert)
                text::text_edit_insert(draft, change.text);
            else
            {
                for (std::size_t index { 0 }; index < change.count; ++index)
                {
                    if (change.kind == action::backspace)
                        text::text_edit_backspace(draft);
                    else
                        text::text_edit_delete_word_left(draft);
                }
            }
            document.text = std::move(draft.text);
            document.caret = draft.caret;
            document.anchor = draft.anchor;
        }
    }

    std::size_t composition_overlay::placement::map(const std::size_t offset) const noexcept
    {
        return target + std::min(offset - std::min(offset, source), length);
    }

    void composition_overlay::begin(const text_input_document& app, const text_input_document& rest, std::vector<change> sent)
    {
        if (active_)
            return;
        active_ = true;
        awaiting_ = false;
        app_ = app;
        rest_ = rest;
        ground_ = rest;
        sent_ = std::move(sent);
        seen_sequence_ = app.applied_sequence;
        released_ = 0;
        late_edits_.clear();
    }

    void composition_overlay::end() noexcept
    {
        active_ = false;
        awaiting_ = false;
        sent_.clear();
        late_edits_.clear();
    }

    void composition_overlay::note_input(const std::uint64_t ticket, const clock::time_point now) noexcept
    {
        awaiting_ = true;
        input_ = ticket;
        input_ticket_ = unknown_ticket;
        report_deadline_ = now + answer_wait;
    }

    void composition_overlay::note_character(const char32_t character, const std::uint64_t ticket, const text_input_document& rest)
    {
        rest_ = rest;
        change typed {};
        if (character == U'\b')
            typed.kind = change::action::backspace;
        else if (character == 0x7Fu)
            typed.kind = change::action::delete_word_left;
        else
            typed.text = text::text_edit_encode_utf8(character);
        typed.ticket = unknown_ticket;
        typed.input = ticket;
        apply(ground_, typed);
        const bool full { std::ranges::count(sent_, std::uint64_t { 0 }, &change::sequence) >= static_cast<std::ptrdiff_t>(character_limit) };
        if (full && sent_.back().sequence == 0 && sent_.back().kind == typed.kind)
        {
            change& last { sent_.back() };
            last.text += typed.text;
            last.ticket = typed.ticket;
            last.input = typed.input;
            ++last.count;
            return;
        }
        sent_.push_back(std::move(typed));
    }

    void composition_overlay::note_report(const std::uint64_t ticket, const std::uint64_t posted) noexcept
    {
        for (change& typed : sent_)
        {
            if (typed.ticket == unknown_ticket && typed.input <= ticket)
                typed.ticket = posted;
        }
        if (awaiting_ && input_ticket_ == unknown_ticket && input_ <= ticket)
            input_ticket_ = posted;
    }

    void composition_overlay::note_posted(const std::uint64_t posted) noexcept
    {
        // 알림을 기다리는 입력이 있으면 그 알림이 뒤에 온다. 그때의 표가 이 메시지도 덮는다.
        if (awaiting_ && input_ticket_ == unknown_ticket)
            return;
        awaiting_ = true;
        input_ticket_ = posted;
    }

    std::size_t composition_overlay::answered(const text_input_document& committed, const std::uint64_t handled, const bool guessing, const bool idle, const clock::time_point now, bool& late)
    {
        std::size_t known { 0 };
        bool renumbered { std::exchange(seen_sequence_, committed.applied_sequence) != committed.applied_sequence };
        if (renumbered && committed.applied_sequence != 0)
        {
            if (const auto found { std::ranges::find(sent_, committed.applied_sequence, &change::sequence) }; found != sent_.end())
            {
                known = static_cast<std::size_t>(found - sent_.begin()) + 1;
                renumbered = false;
                // 처리하고도 답하지 않던 앞의 편집을 앱이 버렸다. 뒤의 편집만 든 글이면 앱이 바꾼 글이 아니라 그 답이다.
                for (std::size_t dropped { 1 }; late == false && dropped <= known && sent_[dropped - 1].handled_at.has_value(); ++dropped)
                {
                    text_input_document kept { app_ };
                    for (std::size_t index { dropped }; index < known; ++index)
                        apply(kept, sent_[index]);
                    late = kept.text == committed.text;
                }
            }
            else if (committed.applied_sequence <= released_)
            {
                late = true;
                // 뒤늦은 답을 받는 편집의 번호면 같은 초안이다. 그 뒤에 보낸 편집의 번호도 온다.
                if (std::ranges::find(late_edits_, committed.applied_sequence, &change::sequence) != late_edits_.end())
                    renumbered = false;
            }
        }

        // 번호를 돌려주지 않는 앱도 앞의 편집을 버리고 뒤의 것만 적용할 수 있다. 번호가 없으므로 답하지 않은 앞의 편집을 뺀 글로만
        // 알아본다.
        if (committed.applied_sequence == 0 && renumbered == false && committed.text != app_.text && landed(app_, committed, handled, 0, known).has_value() == false)
        {
            for (std::size_t dropped { 1 }; dropped < sent_.size() && sent_[dropped - 1].handled_at.has_value(); ++dropped)
            {
                if (landed(app_, committed, handled, dropped, dropped).has_value())
                {
                    late = true;
                    sent_.erase(sent_.begin(), sent_.begin() + static_cast<std::ptrdiff_t>(dropped));
                    break;
                }
            }
        }

        // 놓은 편집을 앱이 뒤늦게 적용했으면 그 글이 앞에 얹혀 온다. 그 뒤에 보낸 편집까지 함께 들었을 수 있다.
        //  - 보낸 편집만으로 맞는 글이면 그것이 답이다. 앞의 것을 버린 앱에 같은 음절을 다시 확정했을 수 있다.
        if (late_edits_.empty() == false && committed.text != app_.text && landed(app_, committed, handled, 0, known).has_value() == false)
        {
            text_input_document base { app_ };
            for (auto edit { late_edits_.begin() }; edit != late_edits_.end(); ++edit)
            {
                apply(base, *edit);
                if (const std::optional<std::size_t> count { landed(base, committed, handled, 0, known) }; count.has_value())
                {
                    late = true;
                    known = *count;
                    app_ = std::move(base);
                    late_edits_.erase(late_edits_.begin(), edit + 1);
                    break;
                }
            }
        }
        // 번호가 왔으면 거기까지는 답이 끝났다.
        if (committed.applied_sequence != 0)
            std::erase_if(late_edits_, [&](const change& edit) { return edit.sequence <= committed.applied_sequence; });

        // 앞의 편집에 가려 아직 답을 따지지 못해도 한도는 처리한 때부터 센다.
        //  - 위의 판정은 이 tree보다 먼저 처리한 것만 '답하지 않은 것'으로 읽는다. 그 뒤에 적는다.
        for (std::size_t index { known }; index < sent_.size() && sent_[index].ticket <= handled; ++index)
        {
            change& edit { sent_[index] };
            if (edit.sequence != 0 && edit.handled_at.has_value() == false)
                edit.handled_at = now;
        }

        // 온 글에 이미 든 편집까지는 답이 왔다. 하나씩 얹어 견주면 함께 온 앞의 것은 답하지 않은 것으로 보인다.
        const std::size_t taken { committed.text == app_.text ? known : landed(app_, committed, handled, 0, known).value_or(known) };
        text_input_document expected { app_ };
        for (std::size_t index { 0 }; index < known; ++index)
            apply(expected, sent_[index]);
        for (; known < sent_.size(); ++known)
        {
            change& next { sent_[known] };
            if (handled < next.ticket)
                break;
            // 앞의 편집을 놓았으면 그 글을 바탕으로 실은 편집은 얹히지 않는다. 앱이 둘 다 미뤘을 수 있어 앞의 것과 함께 뒤늦은
            // 답을 받는다.
            const bool chained { late_edits_.empty() == false && next.base != nullptr && expected.text != *next.base };
            apply(expected, next);
            if (next.sequence == 0)
                continue;
            // 앱은 메시지를 처리했는데 번호를 옮기지 않았다. 번호를 돌려주지 않는 앱이면 글이 같은 것을 답으로 본다. 편집을
            // 미뤄 두고 나중에 적용하는 앱일 수도 있어, 다른 글이면 한도까지만 답을 받는다.
            //  - 번호가 다른 초안의 것이면 그 편집의 번호는 오지 않는다.
            if (known >= taken && renumbered == false && (chained || committed.text != expected.text))
            {
                if (now < *next.handled_at + answer_wait)
                {
                    // 편집을 앱의 글에 얹은 채 기다린다. 얹히지 않는 편집과 아래 둘은 놓고 뒤늦은 답만 받는다.
                    //  - 답을 모르는 입력이 함께 있으면 그 입력이 글을 바꾼 것일 수 있다 (`draft = {}`로 비운 칸). 조합은 온 글
                    //    위로 옮긴다.
                    //  - 번호가 0이면 초안을 새로 지은 것일 수 있다. 얹어 두면 그 사이에 시작한 조합이 앱에 없는 글 위에 선다.
                    //    이미 선 조합은 그 편집 위에 있다. 놓으면 버려야 하므로 한도까지 둔다.
                    if (chained == false && guessing == false && (idle == false || committed.applied_sequence != 0))
                        break;
                    late_edits_.push_back(next);
                }
            }
            released_ = next.sequence;
        }
        return known;
    }

    std::optional<std::size_t> composition_overlay::landed(text_input_document from, const text_input_document& committed, const std::uint64_t handled, const std::size_t first, const std::size_t known) const
    {
        for (std::size_t index { first }; index < known; ++index)
            apply(from, sent_[index]);
        std::optional<std::size_t> result {};
        if (from.text == committed.text)
            result = known;
        for (std::size_t index { known }; index < sent_.size() && (sent_[index].sequence == 0 || sent_[index].ticket <= handled); ++index)
        {
            apply(from, sent_[index]);
            if (from.text == committed.text)
                result = index + 1;
        }
        return result;
    }

    void composition_overlay::take_landed_characters(text_input_document before, const text_input_document& committed)
    {
        if (sent_.empty() || sent_.front().count == 1)
            return;
        change& merged { sent_.front() };
        change one {};
        one.kind = merged.kind;
        std::size_t landed_count { 0 };
        std::size_t landed_bytes { 0 };
        std::size_t begin { 0 };
        for (std::size_t index { 1 }; index < merged.count; ++index)
        {
            std::size_t end { begin };
            if (merged.kind == change::action::insert)
            {
                do
                    ++end;
                while (end < merged.text.size() && character_start(merged.text, end) != end);
                one.text = merged.text.substr(begin, end - begin);
            }
            apply(before, one);
            begin = end;
            if (before.text == committed.text)
            {
                landed_count = index;
                landed_bytes = end;
            }
        }
        merged.text.erase(0, landed_bytes);
        merged.count -= landed_count;
    }

    composition_overlay::step composition_overlay::follow(const text_input_document& committed, const std::uint64_t handled, const std::uint64_t posted, const clock::time_point now, const text_input_document* const shown, const bool written)
    {
        // 알림이 오지 않았다 (input inbox가 넘쳐 버려졌다). 처리한 것으로 보고 지금까지의 표만 기다린다.
        if (awaiting_ && input_ticket_ == unknown_ticket && now >= report_deadline_)
            note_report(input_, posted);
        // 이 글에 답이 실렸을 수 있다. 답이 실린 바로 그 글까지는 앱이 바꾼 것으로 보지 않는다.
        const bool guessing { awaiting_ };
        if (awaiting_ && handled >= input_ticket_)
            awaiting_ = false;

        std::erase_if(late_edits_, [now](const change& edit) { return now >= *edit.handled_at + answer_wait; });
        bool late { false };
        const std::size_t known { answered(committed, handled, guessing, shown == nullptr, now, late) };
        const std::size_t done { landed(app_, committed, handled, 0, known).value_or(known) };
        text_input_document before { std::exchange(app_, committed) };
        for (std::size_t index { 0 }; index < done; ++index)
            apply(before, sent_[index]);
        sent_.erase(sent_.begin(), sent_.begin() + static_cast<std::ptrdiff_t>(done));
        take_landed_characters(std::move(before), committed);

        text_input_document next { committed };
        for (const change& waiting : sent_)
            apply(next, waiting);
        const bool replaced { next.text != ground_.text };
        const bool moved { same_place(next, ground_) == false };
        ground_ = std::move(next);

        if (shown != nullptr)
        {
            const bool movable { written ? inserted(*shown).has_value() : shown->text == rest_.text };
            if (replaced && ((guessing == false && late == false) || movable == false))
                return step::discard;
            // 고른 글을 재변환하는 중에 앱이 그 선택을 풀었다. 바꿀 글이 더는 골라져 있지 않다.
            if (written == false && movable == false && rest_.caret != rest_.anchor && (ground_.caret != rest_.caret || ground_.anchor != rest_.anchor))
                return step::discard;
            return moved ? step::redraw : step::keep;
        }
        if (awaiting_)
            return step::keep;
        if (sent_.empty() && late_edits_.empty())
        {
            end();
            return step::load;
        }
        return same_place(ground_, rest_) ? step::keep : step::load;
    }

    void composition_overlay::loaded()
    {
        rest_ = ground_;
    }

    std::optional<std::u8string_view> composition_overlay::inserted(const text_input_document& shown) const noexcept
    {
        const std::u8string_view text { shown.text };
        const std::u8string_view before { rest_.text };
        const auto [begin, end] { std::minmax({ std::min(rest_.caret, before.size()), std::min(rest_.anchor, before.size()) }) };
        const std::u8string_view head { before.substr(0, begin) };
        const std::u8string_view tail { before.substr(end) };
        if (text.size() < head.size() + tail.size() || text.starts_with(head) == false || text.ends_with(tail) == false)
            return std::nullopt;
        return text.substr(head.size(), text.size() - head.size() - tail.size());
    }

    std::optional<composition_overlay::placement> composition_overlay::place(const text_input_document& shown, const bool written) const
    {
        const std::optional<std::u8string_view> text { inserted(shown) };
        if (text.has_value() == false || (written == false && shown.text != rest_.text))
            return std::nullopt;
        placement result {};
        result.document = ground_;
        const auto [begin, end] { std::minmax({ std::min(ground_.caret, ground_.text.size()), std::min(ground_.anchor, ground_.text.size()) }) };
        result.source = std::min(rest_.caret, rest_.anchor);
        result.target = begin;
        result.length = text->size();
        if (written == false)
        {
            // 고른 글이 그대로 있을 뿐이다. 앱의 선택이 풀렸으면 조합은 앱의 caret에 빈 채로 선다.
            if (std::u8string_view { ground_.text }.substr(begin, end - begin) != *text)
                result.length = 0;
        }
        // 조합 글을 비웠으면 앱의 선택은 그대로다. 지우는 것은 확정할 때 정한다.
        else if (text->empty() == false)
            result.document.text.replace(begin, end - begin, *text);
        result.document.caret = result.map(shown.caret);
        result.document.anchor = result.map(shown.anchor);
        return result;
    }

    std::pair<std::size_t, std::size_t> composition_overlay::locate(const placement& placed, const text_input_document& shown, const std::size_t begin, const std::size_t end) const
    {
        const std::pair<std::size_t, std::size_t> inside { placed.map(begin), placed.map(end) };
        const std::optional<std::u8string_view> text { inserted(shown) };
        if (text.has_value() == false)
            return inside;
        const std::size_t composed { placed.source + text->size() };

        // 입력기의 문서와 앱의 글에서 앞과 뒤가 같은 만큼이다. 키는 그 사이만 바꿨다.
        const std::u8string_view from { rest_.text };
        const std::u8string_view onto { ground_.text };
        const std::size_t shorter { std::min(from.size(), onto.size()) };
        const std::size_t head { character_start(from, static_cast<std::size_t>(std::ranges::mismatch(from, onto).in1 - from.begin())) };
        std::size_t tail { 0 };
        while (tail < shorter - head && from[from.size() - tail - 1] == onto[onto.size() - tail - 1])
            ++tail;
        while (tail > 0 && character_start(from, from.size() - tail) != from.size() - tail)
            --tail;

        const auto [cut_begin, cut_end] { std::minmax({ std::min(ground_.caret, onto.size()), std::min(ground_.anchor, onto.size()) }) };
        const bool replaced { placed.document.text != ground_.text };
        // 조합 밖의 글자 하나를 옮긴다. `first`면 그 글자의 처음, 아니면 끝을 옮긴다.
        const auto move = [&](const std::size_t offset, const bool first) -> std::optional<std::size_t> {
            const bool after { offset > placed.source || (first && offset >= composed) };
            const std::size_t source { after ? offset + from.size() - shown.text.size() : offset };
            std::size_t place { source };
            if (first ? source >= head : source > head)
            {
                if (first ? source < from.size() - tail : source <= from.size() - tail)
                    return std::nullopt;
                place = source + onto.size() - from.size();
            }
            if (replaced == false || (first ? place < cut_begin : place <= cut_begin))
                return place;
            // 조합이 대신한 고른 글이다.
            if (first ? place < cut_end : place <= cut_end)
                return std::nullopt;
            return place + placed.document.text.size() - onto.size();
        };

        // 구간의 처음은 뒤 글자를, 끝은 앞 글자를 따라간다. 빈 구간은 조합에서 먼 쪽 글자를 따라간다.
        const bool empty { begin >= end };
        std::pair<std::optional<std::size_t>, std::optional<std::size_t>> outside { inside };
        if (begin < placed.source || (begin >= composed && (empty == false || begin > composed)))
            outside.first = move(begin, empty == false || begin < placed.source);
        if (empty)
            outside.second = outside.first;
        else if (end <= placed.source || end > composed)
            outside.second = move(end, false);
        const std::pair<std::size_t, std::size_t> result { outside.first.value_or(inside.first), outside.second.value_or(inside.second) };
        return result.first > result.second || (empty == false && result.first == result.second) ? inside : result;
    }

    std::optional<text_edit_request> composition_overlay::commit(const text_input_document& shown, const std::uint64_t sequence, const bool written, const std::optional<text::text_change> replacement)
    {
        text_edit_request edit {};
        edit.sequence = sequence;
        change sent {};
        sent.sequence = sequence;
        sent.ticket = unknown_ticket;
        const auto [first, last] { std::minmax(rest_.caret, rest_.anchor) };
        const bool at_selection { replacement.has_value() == false || (replacement->offset == first && replacement->removed == last - first) };
        if (const std::optional<std::u8string_view> text { inserted(shown) }; written && at_selection && text.has_value() && text->empty() == false)
        {
            edit.command = text::text_edit_command::insert;
            edit.text = std::u8string { *text };
            sent.text = edit.text;
        }
        else
        {
            // 고른 글을 지웠거나, 선택만 옮겼거나, 있던 글을 재변환했다. 앱의 글이 입력기의 문서와 같을 때만 듣는 전체 교체로
            // 보낸다. 다르면 앱이 거절하고 앱의 글이 남는다.
            if (same_place(shown, rest_))
                return std::nullopt;
            edit.command = text::text_edit_command::replace_all;
            edit.text = shown.text;
            edit.offset = shown.caret;
            edit.anchor = shown.anchor;
            edit.base = std::make_shared<const std::u8string>(rest_.text);
            if (shown.text != rest_.text)
                edit.replacement = replacement;
            sent.kind = change::action::replace;
            sent.text = shown.text;
            sent.caret = shown.caret;
            sent.anchor = shown.anchor;
            sent.base = edit.base;
        }
        // 다음 조합은 입력기의 caret에서 시작한다. 앱의 caret은 넣은 글의 끝이라 둘이 다를 수 있다.
        rest_ = shown;
        apply(ground_, sent);
        sent_.push_back(std::move(sent));
        return edit;
    }

    void composition_overlay::note_sent(const std::uint64_t posted) noexcept
    {
        if (sent_.empty() == false && sent_.back().sequence != 0 && sent_.back().ticket == unknown_ticket)
            sent_.back().ticket = posted;
    }

    std::optional<composition_overlay::clock::time_point> composition_overlay::deadline() const noexcept
    {
        std::optional<clock::time_point> result {};
        if (active_ && awaiting_ && input_ticket_ == unknown_ticket)
            result = report_deadline_;
        if (active_)
        {
            // 놓은 편집은 처리한 차례대로 쌓인다. 마지막 것까지 지나야 갈림이 끝난다.
            if (late_edits_.empty() == false && (result.has_value() == false || *late_edits_.back().handled_at + answer_wait < *result))
                result = *late_edits_.back().handled_at + answer_wait;
            for (const change& waiting : sent_)
            {
                if (waiting.handled_at.has_value() && (result.has_value() == false || *waiting.handled_at + answer_wait < *result))
                    result = *waiting.handled_at + answer_wait;
            }
        }
        return result;
    }
}

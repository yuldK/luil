#include "macos/ime_document.h"

#include "macos/accessibility_mapping.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace luil::macos {
    std::optional<text_span> utf8_span(const std::u8string_view text, const std::size_t location, const std::size_t length) noexcept
    {
        const std::size_t total { ax_utf16_length(text) };
        if (location > total || length > total - location)
            return std::nullopt;
        return text_span { ax_utf8_offset(text, location), ax_utf8_offset(text, location + length) };
    }

    text_input_document replace_text(const text_input_document& document, const std::size_t begin, const std::size_t end, const std::u8string_view text)
    {
        const std::size_t first { std::min(begin, document.text.size()) };
        const std::size_t last { std::clamp(end, first, document.text.size()) };
        text_input_document replaced { document };
        replaced.text.replace(first, last - first, text);
        replaced.caret = first + text.size();
        replaced.anchor = replaced.caret;
        return replaced;
    }

    bool continues_composition(const text_input_target target, const text_field& field, const text_input_target focused_target, const text_field& focused_field) noexcept
    {
        return target == focused_target && field == focused_field;
    }

    std::u8string_view fitting_text(const text_input_document& document, const std::u8string_view text) noexcept
    {
        return document.multiline ? text : single_line_paste_text(text);
    }

    text_edit_request replacement_request(const text_input_target target, const text_input_document& base, const text_input_document& document, const std::uint64_t sequence)
    {
        text_edit_request request {};
        request.target = target;
        request.command = text::text_edit_command::replace_all;
        request.text = document.text;
        request.offset = document.caret;
        request.anchor = document.anchor;
        request.sequence = sequence;
        request.base = std::make_shared<const std::u8string>(base.text);
        return request;
    }

    std::uint64_t committed_shadow::record(const text_field& field, text_input_document document, const std::chrono::steady_clock::time_point now, const text_input_document& committed, const std::optional<std::u8string_view> base)
    {
        std::optional<change> edit {};
        if (base.has_value())
            edit = inserted(resolve(field, committed, now, base), *base, document);
        pending_input& pending { open(field, committed, now, base) };
        pending.inputs.push_back({ ++sequence_, document.text, 0, std::move(edit) });
        pending.document = std::move(document);
        pending.deadline = now + acknowledge_wait;
        return sequence_;
    }

    void committed_shadow::note_typed(const text_field& field, const char32_t character, const text_input_document& committed, const std::chrono::steady_clock::time_point now)
    {
        // 답하지 않은 글자마다 글의 사본을 든다. 멈춘 앱에 키를 눌러 두어도 끝없이 쌓지 않는다. 넘친 글자는 앞의 것과 합친다.
        constexpr std::size_t pending_limit { 32 };
        if (committed.read_only || committed.secret)
            return;
        // 글자도 앱이 거르거나 다르게 쓸 수 있어 결과를 확실히는 모른다. 앞선 키가 있으면 그 답과 함께 새로 기다린다.
        if (awaiting_key(field) == false)
            key_ = unanswered_key { field, 0, 0, now + acknowledge_wait };
        // 처리한 키는 표를 새로 받는 때부터 한도를 센다. 처리하지 않은 키의 한도는 늘리지 않는다.
        else if (key_->key == 0)
            key_->deadline = now + acknowledge_wait;
        key_->message = 0;
        key_->typed = true;

        change edit {};
        if (character == U'\b')
            edit.command = text::text_edit_command::backspace;
        else if (character == 0x7Fu)
            edit.command = text::text_edit_command::delete_word_left;
        else if (character >= U' ')
            edit.text = text::text_edit_encode_utf8(character);
        text_input_document document { resolve(field, committed, now) };
        const std::u8string before { document.text };
        apply(document, edit);
        if (document.text == before)
            return;

        pending_input& pending { open(field, committed, now, std::nullopt) };
        sent_input* const last { pending.inputs.size() >= pending_limit ? &pending.inputs.back() : nullptr };
        if (last != nullptr && last->sequence == 0 && last->edit->command == edit.command)
        {
            last->text = document.text;
            last->edit->text += edit.text;
            ++last->edit->count;
        }
        else
            pending.inputs.push_back({ 0, document.text, 0, std::move(edit) });
        pending.document = std::move(document);
        pending.typed_deadline = now + typed_wait;
    }

    void committed_shadow::note_sent(const std::uint64_t sequence, const std::uint64_t ticket)
    {
        if (pending_.has_value() == false)
            return;
        const auto sent { std::ranges::find(pending_->inputs, sequence, &sent_input::sequence) };
        if (sequence == 0 || sent == pending_->inputs.end())
            return;
        sent->ticket = ticket;
        // 키의 답을 모른 채 지은 글이다. 이 편집의 답까지 와야 그림자와 앱의 글이 다시 맞는다. 표가 없으면 이미 아는 키의 표를
        // 지우지 않는다.
        if (ticket != 0 && awaiting_key(pending_->field) && key_->key == 0)
            key_->message = ticket;
    }

    void committed_shadow::note_key(const text_field& field, const std::uint64_t key, const std::chrono::steady_clock::time_point now)
    {
        key_ = unanswered_key { field, key, 0, now + acknowledge_wait };
    }

    bool committed_shadow::note_key_report(const std::uint64_t key) noexcept
    {
        // 알림은 보낸 차례로 온다. 앞선 키의 알림이 없으면 입력 inbox가 버린 것이다.
        if (key_.has_value() == false || key_->key == 0 || key_->key > key)
            return false;
        key_->key = 0;
        return key_->message == 0;
    }

    void committed_shadow::note_unnumbered(const text_field& field, const std::uint64_t ticket)
    {
        if (ticket == 0)
            return;
        if (awaiting_key(field) == false)
            key_ = unanswered_key { field };
        if (key_->key == 0)
            key_->message = ticket;
    }

    void committed_shadow::note_message(const std::uint64_t ticket) noexcept
    {
        if (key_.has_value() && key_->key == 0 && key_->message == 0)
            key_->message = ticket;
    }

    composition_change committed_shadow::settle(const text_field& field, const text_input_document* const base, const text_input_document& committed, const std::uint64_t handled, const std::chrono::steady_clock::time_point now)
    {
        handled_ = handled;
        // 읽기 전용 칸에는 편집을 보내지 않는다. 답이 없을 그림자를 남기면 다시 편집할 수 있게 된 칸에 되살아난다.
        if (committed.read_only && pending_.has_value() && pending_->field == field)
            pending_.reset();
        if (committed.read_only && released_.has_value() && released_->field == field)
            released_.reset();
        // 조합이 없고 키가 처리됐으면 표는 다음 조합 표시가 준다. 앱이 멈춰 있어도 그 조합이 답을 따라가게 남겨 둔다.
        if (key_.has_value() && key_->message == 0 && now >= key_->deadline && (key_->key != 0 || base != nullptr))
            key_.reset();

        // 키의 답이 실린 tree다. 이 뒤의 변경은 앱이 바꾼 것이다.
        const bool answered { key_.has_value() && key_->key == 0 && key_->message != 0 && key_->message <= handled };
        // 글자는 아직 input thread에 있었을 수 있다. 그때 본 답은 한 번 더 확인한다.
        const bool recheck { answered && key_->typed };
        const bool settled { answered && recheck == false };
        if (recheck)
        {
            key_->typed = false;
            key_->message = 0;
            key_->deadline = now + acknowledge_wait;
        }
        // 그 칸으로 보낸 것이 모두 처리됐다. 답의 글이 우연히 처음 글과 같아도 더 기다리지 않는다.
        if (settled && pending_.has_value() && pending_->field == key_->field)
        {
            // 초점이 떠난 칸의 편집은 지금 칸의 글과 견줄 수 없다.
            if (pending_->field == field)
                release_unanswered(pending_->inputs.size(), committed, now);
            pending_.reset();
        }

        const std::optional<std::u8string_view> base_text { base != nullptr ? std::optional<std::u8string_view> { base->text } : std::nullopt };
        const bool own { advance(field, committed, now, base_text) };
        const progress current { progress_of(field, committed, now, base_text) };
        composition_change change {};
        if (base != nullptr)
        {
            change.document = resolve(field, committed, now, base_text);
            if (change.document.text != base->text)
                change.step = awaiting_key(field) || own ? composition_step::follow : composition_step::discard;
            // 다시 확인할 표는 host가 조합 표시를 다시 보내야 얻는다.
            else if (change.document.caret != base->caret || change.document.anchor != base->anchor || recheck)
                change.step = composition_step::follow;
        }

        // 앱의 글로 돌아간 기다림을 남기지 않는다. 키의 답이 온 뒤에는 처리한 편집을 다시 기다리는 것으로 읽힌다.
        if (current.waiting == false && change.step == composition_step::follow && pending_.has_value())
        {
            release_unanswered(current.answered, committed, now);
            pending_.reset();
        }
        if (settled)
            key_.reset();
        return change;
    }

    bool committed_shadow::awaiting_key(const text_field& field) const
    {
        return key_.has_value() && key_->field == field;
    }

    bool committed_shadow::accepts_late_answer(const text_field& field, const std::chrono::steady_clock::time_point now) const
    {
        return released_.has_value() && released_->field == field && now < released_->deadline;
    }

    void committed_shadow::apply(text_input_document& document, const change& edit)
    {
        text::text_edit_state draft {};
        draft.text = std::move(document.text);
        draft.caret = document.caret;
        draft.anchor = document.anchor;
        if (edit.command == text::text_edit_command::insert)
            text::text_edit_insert(draft, edit.text);
        else
            for (std::size_t index { 0 }; index < edit.count; ++index)
            {
                if (edit.command == text::text_edit_command::backspace)
                    text::text_edit_backspace(draft);
                else
                    text::text_edit_delete_word_left(draft);
            }
        document.text = std::move(draft.text);
        document.caret = draft.caret;
        document.anchor = draft.anchor;
    }

    std::optional<committed_shadow::change> committed_shadow::inserted(const text_input_document& before, const std::u8string_view base, const text_input_document& document)
    {
        if (document.caret > document.text.size() || document.text.size() - document.caret > base.size())
            return std::nullopt;
        // 넣은 글의 뒤는 `base`에 있던 글이다. 고른 글을 대신했으면 넣은 자리의 처음은 선택으로만 안다.
        const std::size_t end { base.size() - (document.text.size() - document.caret) };
        std::size_t begin { end };
        if (before.text == base)
        {
            begin = std::min(before.caret, before.anchor);
            if (std::max(before.caret, before.anchor) != end)
                return std::nullopt;
        }
        const std::u8string_view text { document.text };
        if (begin >= document.caret || text.substr(0, begin) != base.substr(0, begin) || text.substr(document.caret) != base.substr(end))
            return std::nullopt;
        return change { text::text_edit_command::insert, std::u8string { text.substr(begin, document.caret - begin) } };
    }

    bool committed_shadow::advance(const text_field& field, const text_input_document& committed, const std::chrono::steady_clock::time_point now, const std::optional<std::u8string_view> base)
    {
        const bool late { take_late_answer(field, committed, now) };
        const bool own { advance_pending(field, committed, now, base, late) };
        if (released_.has_value() == false || released_->field != field)
            return late || own;
        // 놓은 편집보다 뒤의 번호가 왔으면 놓은 것의 답은 더 오지 않는다.
        const bool expected { pending_.has_value() && pending_->field == field && pending_->uneven };
        if (committed.applied_sequence > released_->last || (now >= released_->deadline && expected == false))
            released_.reset();
        else
            released_->ground = committed;
        return late || own;
    }

    bool committed_shadow::take_late_answer(const text_field& field, const text_input_document& committed, const std::chrono::steady_clock::time_point now)
    {
        if (accepts_late_answer(field, now) == false)
            return false;
        std::vector<sent_input>& inputs { released_->inputs };
        const std::uint64_t sequence { committed.applied_sequence };
        std::size_t landed { 0 };
        if (sequence != 0)
        {
            if (sequence < released_->first || sequence > released_->last)
                return false;
            landed = static_cast<std::size_t>(std::ranges::upper_bound(inputs, sequence, {}, &sent_input::sequence) - inputs.begin());
        }
        else if (committed.text != released_->ground.text)
        {
            text_input_document document { released_->ground };
            for (std::size_t index { 0 }; index < inputs.size() && landed == 0; ++index)
            {
                // 보낼 때 센 글에는 먼저 놓은 편집이 없다. 앱이 앞의 것을 버리고 그 편집만 적용한 글이다. 얹을 수 없는 편집은 그
                // 글로만 알고, 그 뒤의 글은 알 수 없다.
                const bool known { inputs[index].edit.has_value() };
                if (known)
                    apply(document, *inputs[index].edit);
                if (committed.text == inputs[index].text || (known && committed.text == document.text))
                    landed = index + 1;
                if (known == false)
                    break;
            }
            if (landed == 0)
                return false;
        }
        else
            return false;

        released_->first = sequence != 0 ? sequence + 1 : inputs[landed - 1].sequence + 1;
        inputs.erase(inputs.begin(), inputs.begin() + static_cast<std::ptrdiff_t>(landed));
        if (inputs.empty())
            released_.reset();
        return true;
    }

    void committed_shadow::release(const std::span<const sent_input> edits, const text_input_document& committed, const std::chrono::steady_clock::time_point now)
    {
        constexpr std::size_t released_limit { 32 };
        if (accepts_late_answer(pending_->field, now) == false)
            released_ = released_wait { .field = pending_->field, .first = edits.front().sequence };
        std::vector<sent_input>& inputs { released_->inputs };
        inputs.insert(inputs.end(), edits.begin(), edits.end());
        if (inputs.size() > released_limit)
            inputs.erase(inputs.begin(), inputs.end() - static_cast<std::ptrdiff_t>(released_limit));
        released_->last = inputs.back().sequence;
        released_->ground = committed;
        released_->deadline = now + acknowledge_wait;
    }

    void committed_shadow::release_unanswered(const std::size_t count, const text_input_document& committed, const std::chrono::steady_clock::time_point now)
    {
        if (awaiting_key(pending_->field) == false)
            return;
        const std::span<const sent_input> inputs { std::span { pending_->inputs }.first(count) };
        // 번호가 없으면 키가 바꾼 글과 확정이 든 글이 갈리지 않는다. caret 앞에 보낸 글이 차례로 있으면 거기까지는 이미 적용됐다.
        std::size_t landed { 0 };
        if (committed.applied_sequence == 0)
        {
            const std::u8string_view before { std::u8string_view { committed.text }.substr(0, committed.caret) };
            std::u8string sent {};
            for (std::size_t index { 0 }; index < inputs.size(); ++index)
            {
                const std::optional<change>& edit { inputs[index].edit };
                if (edit.has_value() == false || edit->command != text::text_edit_command::insert)
                    break;
                sent += edit->text;
                if (before.ends_with(sent))
                    landed = index + 1;
            }
        }
        std::vector<sent_input> unanswered {};
        for (const sent_input& input : inputs.subspan(landed))
            if (input.sequence > committed.applied_sequence)
                unanswered.push_back(input);
        if (unanswered.empty() == false)
            release(unanswered, committed, now);
    }

    void committed_shadow::rebase(const std::size_t done, const text_input_document& committed)
    {
        std::vector<sent_input>& inputs { pending_->inputs };
        // 보낼 때 센 글이 그대로 왔으면 나머지는 이미 그 글 위에 있다. 멈췄던 앱이 확정을 하나씩 처리할 때마다 다시 세지 않는다.
        const bool expected { committed.text == (done != 0 ? inputs[done - 1].text : pending_->seen_text) };
        inputs.erase(inputs.begin(), inputs.begin() + static_cast<std::ptrdiff_t>(done));
        // 이 글을 보내기 전에 본 것으로 삼아야 앱이 멈춘 동안 기한을 넘겨도 기다린다.
        pending_->seen_text = committed.text;
        pending_->seen_sequence = committed.applied_sequence;
        if (expected || std::ranges::any_of(inputs, [](const sent_input& input) { return input.edit.has_value() == false; }))
            return;
        text_input_document document { committed };
        for (sent_input& input : inputs)
        {
            apply(document, *input.edit);
            input.text = document.text;
        }
        pending_->document = std::move(document);
    }

    bool committed_shadow::explains(const text_input_document& committed, const std::size_t answered) const
    {
        if (answered == 0)
            return false;
        const auto begin { pending_->inputs.begin() };
        const auto end { begin + static_cast<std::ptrdiff_t>(answered) };
        const auto fixed = [](const sent_input& input) {
            return input.edit.has_value() == false;
        };
        if (committed.text == pending_->inputs[answered - 1].text || std::any_of(begin, end, fixed))
            return true;
        if (released_.has_value() == false || released_->field != pending_->field)
            return false;
        if (std::ranges::any_of(released_->inputs, fixed))
            return true;

        // 앱이 놓은 편집을 앞에서부터 어디까지 적용했는지는 모른다.
        text_input_document ground { released_->ground };
        for (const sent_input& released : released_->inputs)
        {
            apply(ground, *released.edit);
            text_input_document document { ground };
            for (auto input { begin }; input != end; ++input)
                apply(document, *input->edit);
            if (document.text == committed.text)
                return true;
        }
        return false;
    }

    std::size_t committed_shadow::landed_with_released(const text_input_document& committed, const std::chrono::steady_clock::time_point now) const
    {
        const auto fixed = [](const sent_input& input) {
            return input.edit.has_value() == false;
        };
        if (committed.applied_sequence != 0 || accepts_late_answer(pending_->field, now) == false || committed.text == released_->ground.text
            || std::ranges::any_of(released_->inputs, fixed))
            return 0;
        text_input_document document { released_->ground };
        for (const sent_input& released : released_->inputs)
            apply(document, *released.edit);
        const std::vector<sent_input>& inputs { pending_->inputs };
        for (std::size_t index { 0 }; index < inputs.size() && fixed(inputs[index]) == false && inputs[index].ticket <= handled_; ++index)
        {
            apply(document, *inputs[index].edit);
            if (document.text == committed.text)
                return index + 1;
        }
        return 0;
    }

    bool committed_shadow::advance_pending(const text_field& field, const text_input_document& committed, const std::chrono::steady_clock::time_point now, const std::optional<std::u8string_view> base, const bool late)
    {
        if (pending_.has_value() == false || pending_->field != field)
            return false;
        const std::vector<sent_input>& inputs { pending_->inputs };
        const std::size_t together { landed_with_released(committed, now) };
        if (together != 0)
            released_.reset();
        const std::size_t answered { std::max(together, progress_of(field, committed, now, base).answered) };
        const bool explained { together != 0 || (pending_->uneven && (awaiting_key(field) || explains(committed, answered))) };
        // 답이 모두 왔다. 남겨 두면 그 뒤에 앱이 초안을 새로 지어 번호가 0으로 돌아간 것을 답이 아직인 0으로 읽는다.
        if (answered == inputs.size())
        {
            release_unanswered(answered, committed, now);
            pending_.reset();
            return explained;
        }

        // 처리한 것이 분명한데 답이 없다. 앱이 버렸거나, 초안을 새로 지었거나, 나중에 적용한다. 기다리면 앱에 없는 글 위에 다음
        // 조합이 선다.
        //  - 앱이 뒤처졌으면 앞의 것만 처리했다. 남은 편집은 기다린다.
        //  - 키의 답이 함께 가는 중이면 그 답이 기다림을 끝낸다.
        //  - 번호가 작아졌으면 앱이 초안을 새로 지은 것이다. 놓지 않아도 `progress_of`가 기다리지 않는다.
        const auto rest { inputs.begin() + static_cast<std::ptrdiff_t>(answered) };
        std::size_t done { answered };
        if (awaiting_key(field) == false && committed.applied_sequence >= pending_->seen_sequence
            && std::all_of(rest, inputs.end(), [](const sent_input& input) { return input.sequence != 0 && input.ticket != 0; }))
            done = static_cast<std::size_t>(std::find_if(rest, inputs.end(), [this](const sent_input& input) { return input.ticket > handled_; }) - inputs.begin());
        const bool released { done != answered };
        if (released)
        {
            release(std::span { inputs }.subspan(answered, done - answered), committed, now);
            pending_->uneven = true;
        }
        if (done == inputs.size())
        {
            pending_.reset();
            return true;
        }
        if (released || (pending_->uneven && late) || (explained && answered != 0))
        {
            release_unanswered(answered, committed, now);
            rebase(done, committed);
        }
        return released || explained;
    }

    committed_shadow::progress committed_shadow::progress_of(const text_field& field, const text_input_document& committed, const std::chrono::steady_clock::time_point now, const std::optional<std::u8string_view> base) const
    {
        // 번호가 작아졌으면 앱이 초안을 새로 지은 것이다. 앞서 보낸 편집의 번호는 그 초안에 오지 않을 수 있다.
        if (pending_.has_value() == false || committed.read_only || pending_->field != field || committed.applied_sequence < pending_->seen_sequence)
            return {};

        // 앞선 확정만 실린 tree의 번호는 마지막 번호보다 작다. 그 중간 글도 건너뛴다.
        //  - 키의 답이 함께 가는 중이면 표로도 가린다. 처리했는데 번호가 없는 것은 그 키에 앱이 초안을 새로 지은 것이다
        //    (보내고 `draft = {}`로 비우는 칸).
        //  - 처리한 편집의 글이 그대로 왔으면 번호를 옮기지 않는 앱의 답이다.
        const std::vector<sent_input>& inputs { pending_->inputs };
        const bool with_key { awaiting_key(field) };
        std::size_t answered { 0 };
        for (std::size_t index { 0 }; index < inputs.size(); ++index)
            if (inputs[index].sequence != 0
                && (inputs[index].sequence <= committed.applied_sequence
                    || (inputs[index].ticket != 0 && inputs[index].ticket <= handled_ && (with_key || inputs[index].text == committed.text))))
                answered = index + 1;
        // 글자에는 번호가 없다. 그 글자까지 들어간 글이 온 것을 답으로 본다.
        const std::u8string& last { answered != 0 ? inputs[answered - 1].text : pending_->seen_text };
        bool untouched { committed.text == last && (answered != 0 || committed.applied_sequence == pending_->seen_sequence) };
        if (committed.text != last)
            for (std::size_t index { answered }; index < inputs.size() && inputs[index].sequence == 0; ++index)
                if (inputs[index].text == committed.text)
                {
                    answered = index + 1;
                    untouched = true;
                    break;
                }
        if (answered == inputs.size())
            return { answered, false };

        const bool only_typed { std::all_of(inputs.begin() + static_cast<std::ptrdiff_t>(answered), inputs.end(), [](const sent_input& input) { return input.sequence == 0; }) };
        // 조합이 있으면 기한이 아니라 조합이 그 글자 위에 섰는가로 가린다. 바탕을 뜬 때와 답이 갈리지 않는다.
        if (only_typed)
            return { answered, untouched && (base.has_value() ? *base == pending_->document.text : now < pending_->typed_deadline) };
        // 표가 아직이면 앱이 처리하지 않은 것이 분명하다. 번호가 0이어도 새로 지은 초안과 헷갈리지 않는다.
        const bool unhandled { std::any_of(inputs.begin() + static_cast<std::ptrdiff_t>(answered), inputs.end(), [this](const sent_input& input) { return input.ticket > handled_; }) };
        return { answered, now < pending_->deadline || (untouched && committed.applied_sequence != 0) || (unhandled && (untouched || with_key)) };
    }

    committed_shadow::pending_input& committed_shadow::open(const text_field& field, const text_input_document& committed, const std::chrono::steady_clock::time_point now, const std::optional<std::u8string_view> base)
    {
        const progress current { progress_of(field, committed, now, base) };
        if (current.waiting == false)
        {
            if (pending_.has_value() && pending_->field == field)
                release_unanswered(current.answered, committed, now);
            pending_ = pending_input {};
            pending_->field = field;
            pending_->seen_text = committed.text;
            pending_->seen_sequence = committed.applied_sequence;
            pending_->uneven = accepts_late_answer(field, now);
            return *pending_;
        }
        // 놓은 편집이 있으면 답으로 온 글이 보낸 글과 다를 수 있다. 덜어 내는 것은 새 tree를 맞출 때 한다 (`advance_pending`).
        if (current.answered != 0 && pending_->uneven == false)
        {
            release_unanswered(current.answered, committed, now);
            pending_->inputs.erase(pending_->inputs.begin(), pending_->inputs.begin() + static_cast<std::ptrdiff_t>(current.answered));
            pending_->seen_text = committed.text;
            pending_->seen_sequence = committed.applied_sequence;
        }
        return *pending_;
    }

    text_input_document committed_shadow::resolve(const text_field& field, text_input_document committed, const std::chrono::steady_clock::time_point now, const std::optional<std::u8string_view> base) const
    {
        if (progress_of(field, committed, now, base).waiting == false)
            return committed;
        committed.text = pending_->document.text;
        committed.caret = pending_->document.caret;
        committed.anchor = pending_->document.anchor;
        return committed;
    }
}

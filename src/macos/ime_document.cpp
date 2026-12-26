#include "macos/ime_document.h"

#include "luil/text/text_edit.h"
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
        pending_input& pending { open(field, committed, now, base) };
        pending.inputs.push_back({ ++sequence_, document.text });
        pending.document = std::move(document);
        pending.deadline = now + acknowledge_wait;
        return sequence_;
    }

    void committed_shadow::note_typed(const text_field& field, const char32_t character, const text_input_document& committed, const std::chrono::steady_clock::time_point now)
    {
        // 답하지 않은 글자마다 글의 사본을 든다. 멈춘 앱에 키를 눌러 두어도 끝없이 쌓지 않는다.
        constexpr std::size_t pending_limit { 32 };
        if (committed.read_only || committed.secret)
            return;
        // 글자도 앱이 거르거나 다르게 쓸 수 있어 결과를 확실히는 모른다. 앞선 키가 있으면 그 답과 함께 새로 기다린다.
        if (awaiting_key(field) == false)
            key_ = unanswered_key { field, 0, 0, now + acknowledge_wait };
        key_->message = 0;
        key_->typed = true;

        // controller가 그 글자로 내는 편집과 같은 함수로 고친다.
        text_input_document document { resolve(field, committed, now) };
        text::text_edit_state draft {};
        draft.text = document.text;
        draft.caret = document.caret;
        draft.anchor = document.anchor;
        if (character == U'\b')
            text::text_edit_backspace(draft);
        else if (character == 0x7Fu)
            text::text_edit_delete_word_left(draft);
        else if (character >= U' ')
            text::text_edit_insert(draft, text::text_edit_encode_utf8(character));
        if (draft.text == document.text)
            return;

        pending_input& pending { open(field, committed, now, std::nullopt) };
        if (pending.inputs.size() >= pending_limit)
            return;
        document.text = std::move(draft.text);
        document.caret = draft.caret;
        document.anchor = draft.anchor;
        pending.inputs.push_back({ 0, document.text });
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
        // 키의 답을 모른 채 지은 글이다. 이 편집의 답까지 와야 그림자와 앱의 글이 다시 맞는다.
        if (awaiting_key(pending_->field) && key_->key == 0)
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
            pending_.reset();

        const std::optional<std::u8string_view> base_text { base != nullptr ? std::optional<std::u8string_view> { base->text } : std::nullopt };
        const bool waiting { progress_of(field, committed, now, base_text).waiting };
        composition_change change {};
        if (base != nullptr)
        {
            change.document = resolve(field, committed, now, base_text);
            if (change.document.text != base->text)
                change.step = awaiting_key(field) ? composition_step::follow : composition_step::discard;
            // 다시 확인할 표는 host가 조합 표시를 다시 보내야 얻는다.
            else if (change.document.caret != base->caret || change.document.anchor != base->anchor || recheck)
                change.step = composition_step::follow;
        }

        // 앱의 글로 돌아간 기다림을 남기지 않는다. 키의 답이 온 뒤에는 처리한 편집을 다시 기다리는 것으로 읽힌다.
        if (waiting == false && change.step == composition_step::follow)
            pending_.reset();
        if (settled)
            key_.reset();
        return change;
    }

    bool committed_shadow::awaiting_key(const text_field& field) const
    {
        return key_.has_value() && key_->field == field;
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
            pending_ = pending_input {};
            pending_->field = field;
            pending_->seen_text = committed.text;
            pending_->seen_sequence = committed.applied_sequence;
            return *pending_;
        }
        if (current.answered != 0)
        {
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

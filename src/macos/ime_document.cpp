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

    committed_shadow::progress committed_shadow::progress_of(const text_field& field, const text_input_document& committed, const std::chrono::steady_clock::time_point now, const std::optional<std::u8string_view> base) const
    {
        // 번호가 작아졌으면 앱이 초안을 새로 지은 것이다. 앞서 보낸 편집의 번호는 그 초안에 오지 않을 수 있다.
        if (pending_.has_value() == false || committed.read_only || pending_->field != field || committed.applied_sequence < pending_->seen_sequence)
            return {};

        // 앞선 확정만 실린 tree의 번호는 마지막 번호보다 작다. 그 중간 글도 건너뛴다.
        const std::vector<sent_input>& inputs { pending_->inputs };
        std::size_t answered { 0 };
        for (std::size_t index { 0 }; index < inputs.size(); ++index)
            if (inputs[index].sequence != 0 && inputs[index].sequence <= committed.applied_sequence)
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
        return { answered, now < pending_->deadline || (untouched && committed.applied_sequence != 0) };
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

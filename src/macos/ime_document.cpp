#include "macos/ime_document.h"

#include "macos/accessibility_mapping.h"

#include <algorithm>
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

    std::uint64_t committed_shadow::record(text_field field, text_input_document document, const std::chrono::steady_clock::time_point now)
    {
        ++sequence_;
        pending_ = pending_edit { std::move(field), std::move(document), sequence_, now + acknowledge_wait };
        return sequence_;
    }

    text_input_document committed_shadow::resolve(const text_field& field, text_input_document committed, const std::chrono::steady_clock::time_point now) const
    {
        // 앞선 확정만 실린 tree의 번호는 마지막 번호보다 작다. 그 중간 글도 건너뛴다.
        if (pending_.has_value() == false || committed.read_only || pending_->field != field
            || committed.applied_sequence >= pending_->sequence || now >= pending_->deadline)
            return committed;
        committed.text = pending_->document.text;
        committed.caret = pending_->document.caret;
        committed.anchor = pending_->document.anchor;
        return committed;
    }
}

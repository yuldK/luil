#include "android/android_text_input.h"

#include "text/selection_change.h"

#include <algorithm>
#include <atomic>
#include <utility>

namespace luil::android {
    namespace {
        // 초점이나 Activity를 다시 붙여도 옛 편집의 완료와 겹치지 않는다.
        std::atomic<std::uint64_t> edit_sequence { 0 };
        // UTF-8 글자 하나의 길이다 (첫 바이트로 안다). 잘못된 바이트는 한 바이트로 넘긴다.
        [[nodiscard]] std::size_t sequence_length(const unsigned char lead) noexcept
        {
            if (lead < 0x80u)
                return 1;
            if ((lead & 0xE0u) == 0xC0u)
                return 2;
            if ((lead & 0xF0u) == 0xE0u)
                return 3;
            if ((lead & 0xF8u) == 0xF0u)
                return 4;
            return 1;
        }

        void append_utf8(std::u8string& output, const char32_t codepoint)
        {
            if (codepoint < 0x80u)
                output.push_back(static_cast<char8_t>(codepoint));
            else if (codepoint < 0x800u)
            {
                output.push_back(static_cast<char8_t>(0xC0u | (codepoint >> 6)));
                output.push_back(static_cast<char8_t>(0x80u | (codepoint & 0x3Fu)));
            }
            else if (codepoint < 0x10000u)
            {
                output.push_back(static_cast<char8_t>(0xE0u | (codepoint >> 12)));
                output.push_back(static_cast<char8_t>(0x80u | ((codepoint >> 6) & 0x3Fu)));
                output.push_back(static_cast<char8_t>(0x80u | (codepoint & 0x3Fu)));
            }
            else
            {
                output.push_back(static_cast<char8_t>(0xF0u | (codepoint >> 18)));
                output.push_back(static_cast<char8_t>(0x80u | ((codepoint >> 12) & 0x3Fu)));
                output.push_back(static_cast<char8_t>(0x80u | ((codepoint >> 6) & 0x3Fu)));
                output.push_back(static_cast<char8_t>(0x80u | (codepoint & 0x3Fu)));
            }
        }

        // modified UTF-8의 3바이트 글자 하나를 읽는다 (surrogate 반쪽도 그대로 값이 된다).
        [[nodiscard]] char32_t three_byte_value(const std::string_view text, const std::size_t index) noexcept
        {
            const auto byte = [&](const std::size_t offset) { return static_cast<char32_t>(static_cast<unsigned char>(text[index + offset])); };
            return ((byte(0) & 0x0Fu) << 12) | ((byte(1) & 0x3Fu) << 6) | (byte(2) & 0x3Fu);
        }

        // 칸의 글과 선택을 IME의 상태로 쓴다. 조합 범위는 없다.
        [[nodiscard]] ime_state state_of(const text_input_document& document)
        {
            ime_state state {};
            state.text = document.text;
            state.selection = { utf16_offset_from_utf8(document.text, document.anchor), utf16_offset_from_utf8(document.text, document.caret) };
            return state;
        }

        [[nodiscard]] bool is_high_surrogate(const char32_t value) noexcept
        {
            return value >= 0xD800u && value <= 0xDBFFu;
        }

        [[nodiscard]] bool is_low_surrogate(const char32_t value) noexcept
        {
            return value >= 0xDC00u && value <= 0xDFFFu;
        }
    }

    std::u8string utf8_from_modified_utf8(const std::string_view text)
    {
        std::u8string output {};
        output.reserve(text.size());
        for (std::size_t index { 0 }; index < text.size();)
        {
            const auto lead { static_cast<unsigned char>(text[index]) };
            // U+0000은 `C0 80`으로 온다.
            if (lead == 0xC0u && index + 1 < text.size() && static_cast<unsigned char>(text[index + 1]) == 0x80u)
            {
                output.push_back(char8_t { 0 });
                index += 2;
                continue;
            }
            // BMP 밖 글자는 surrogate 쌍이 3바이트씩 둘로 온다. 하나로 합쳐 4바이트로 쓴다.
            if ((lead & 0xF0u) == 0xE0u && index + 6 <= text.size())
            {
                const char32_t high { three_byte_value(text, index) };
                if (is_high_surrogate(high) && (static_cast<unsigned char>(text[index + 3]) & 0xF0u) == 0xE0u)
                    if (const char32_t low { three_byte_value(text, index + 3) }; is_low_surrogate(low))
                    {
                        append_utf8(output, 0x10000u + ((high - 0xD800u) << 10) + (low - 0xDC00u));
                        index += 6;
                        continue;
                    }
            }
            const std::size_t length { std::min(sequence_length(lead), text.size() - index) };
            for (std::size_t offset { 0 }; offset < length; ++offset)
                output.push_back(static_cast<char8_t>(text[index + offset]));
            index += length;
        }
        return output;
    }

    std::string modified_utf8_from_utf8(const std::u8string_view text)
    {
        std::string output {};
        output.reserve(text.size());
        for (std::size_t index { 0 }; index < text.size();)
        {
            const auto lead { static_cast<unsigned char>(text[index]) };
            if (lead == 0u)
            {
                output.push_back(static_cast<char>(0xC0));
                output.push_back(static_cast<char>(0x80));
                ++index;
                continue;
            }
            const std::size_t length { std::min(sequence_length(lead), text.size() - index) };
            if (length == 4)
            {
                const auto byte = [&](const std::size_t offset) { return static_cast<char32_t>(static_cast<unsigned char>(text[index + offset])); };
                const char32_t codepoint { ((byte(0) & 0x07u) << 18) | ((byte(1) & 0x3Fu) << 12) | ((byte(2) & 0x3Fu) << 6) | (byte(3) & 0x3Fu) };
                const char32_t value { codepoint - 0x10000u };
                for (const char32_t surrogate : { 0xD800u + (value >> 10), 0xDC00u + (value & 0x3FFu) })
                {
                    output.push_back(static_cast<char>(0xE0u | (surrogate >> 12)));
                    output.push_back(static_cast<char>(0x80u | ((surrogate >> 6) & 0x3Fu)));
                    output.push_back(static_cast<char>(0x80u | (surrogate & 0x3Fu)));
                }
                index += 4;
                continue;
            }
            for (std::size_t offset { 0 }; offset < length; ++offset)
                output.push_back(static_cast<char>(text[index + offset]));
            index += length;
        }
        return output;
    }

    std::size_t modified_utf8_size(const std::u8string_view text) noexcept
    {
        std::size_t size { 0 };
        for (std::size_t index { 0 }; index < text.size();)
        {
            const auto lead { static_cast<unsigned char>(text[index]) };
            const std::size_t length { std::min(sequence_length(lead), text.size() - index) };
            // U+0000은 2바이트, BMP 밖 글자는 surrogate 쌍이라 6바이트다.
            if (lead == 0u)
                size += 2;
            else
                size += length == 4 ? 6 : length;
            index += length;
        }
        return size;
    }

    std::size_t utf8_offset_from_utf16(const std::u8string_view text, const std::int32_t index) noexcept
    {
        if (index <= 0)
            return 0;
        std::int32_t units { 0 };
        for (std::size_t offset { 0 }; offset < text.size();)
        {
            const std::size_t length { std::min(sequence_length(static_cast<unsigned char>(text[offset])), text.size() - offset) };
            // BMP 밖 글자는 UTF-16에서 둘이다. 가운데를 가리키면 글자 시작으로 돌린다.
            const std::int32_t width { length == 4 ? 2 : 1 };
            if (units + width > index)
                return offset;
            units += width;
            offset += length;
            if (units == index)
                return offset;
        }
        return text.size();
    }

    std::int32_t utf16_offset_from_utf8(const std::u8string_view text, const std::size_t offset) noexcept
    {
        std::int32_t units { 0 };
        for (std::size_t index { 0 }; index < text.size() && index < offset;)
        {
            const std::size_t length { std::min(sequence_length(static_cast<unsigned char>(text[index])), text.size() - index) };
            units += length == 4 ? 2 : 1;
            index += length;
        }
        return units;
    }

    ime_session::ime_session(text_input_host& host, platform platform)
        : host_ { &host }
        , platform_ { std::move(platform) }
    {
    }

    bool ime_session::prepare_focus_change(const std::chrono::steady_clock::time_point now)
    {
        if (focus_ticket_ != 0 && now < focus_deadline_ && host_->awaiting_focus_commit(focus_ticket_))
            return false;
        focus_ticket_ = 0;
        if (target_ && composing_)
        {
            // 새 칸의 읽기 전용 상태를 이전 칸에 적용하지 않는다. 이전 칸이 그 사이 읽기 전용이 됐을 때만 조합 글을 버린다.
            if (observed_.read_only == false && host_->retained_input_read_only() == false)
            {
                const std::uint64_t sequence { edit_sequence.fetch_add(1, std::memory_order_relaxed) + 1 };
                text_edit_request edit {};
                std::optional<composition_overlay> overlay {};
                if (overlay_.active())
                {
                    // 거절된 전송은 다시 시도한다. 그때 같은 편집이 나오게 사본에서 짓는다.
                    overlay = overlay_;
                    edit = overlay->commit(composed_, sequence, composition_written_, composition_replacement_).value_or(text_edit_request {});
                }
                else
                {
                    edit.command = text::text_edit_command::replace_all;
                    edit.text = composed_.text;
                    edit.offset = composed_.caret;
                    edit.anchor = composed_.anchor;
                    edit.sequence = sequence;
                    edit.base = std::make_shared<const std::u8string>(document_.text);
                    if (document_.text != composed_.text)
                        edit.replacement = composition_replacement_;
                }
                edit.target = *target_;
                // 번호가 없으면 조합 글이 비어 보낼 것이 없다.
                const bool empty { edit.sequence == 0 };
                if (empty == false && host_->retained_input_editable())
                {
                    // 거절된 전송은 다음 동기화에서 재시도한다.
                    const auto ticket { host_->post_focus_commit(std::move(edit)) };
                    if (ticket.has_value() == false)
                        return false;
                    focus_ticket_ = *ticket;
                    focus_deadline_ = now + focus_commit_wait;
                }
                else if (empty == false)
                {
                    // 이전 칸이 화면에서 사라졌다. 앱의 초안은 남아 있으므로 조합 글을 한 번 확정해 보낸다.
                    // 그 칸을 다시 그린 tree는 오지 않을 수 있어 처리를 기다리지 않는다.
                    host_->post_edit(std::move(edit));
                }
                if (empty == false && overlay.has_value())
                {
                    // 초점이 이 칸으로 되돌아올 수 있다. 보낸 것을 적어 두지 않으면 다음 음절과 함께 한 번 더 넣는다.
                    overlay_ = std::move(*overlay);
                    overlay_.note_sent(host_->posted_ticket());
                }
                document_ = composed_;
            }
            composing_ = false;
            text_composition_event clear {};
            clear.target = *target_;
            host_->post_composition(std::move(clear));
        }
        return focus_ticket_ == 0;
    }

    void ime_session::synchronize(const std::chrono::steady_clock::time_point now)
    {
        const std::optional<text_input_target> target { host_->focused_text_target() };
        if ((target != target_ || focus_ticket_ != 0) && prepare_focus_change(now) == false)
            return;
        // 칸의 속성만 물어도 글 전체가 복사된다. 같은 동기화에서는 한 문서에서 읽되, 키보드를 다시 세우며
        // 앱이 글이나 초점을 바꿀 수 있을 때는 돌아온 뒤에 다시 본다.
        const bool configure { target.has_value() && (target != target_ || composing_ == false) };
        const text_input_options options { configure ? host_->input_options() : text_input_options {} };
        text_input_document committed { target.has_value() ? host_->committed_document() : text_input_document {} };
        // 일시적인 읽기 실패의 빈 문서는 앱의 답이 아니다. 같은 칸이면 조합과 답을 기다리는 편집을 그대로 둔다.
        if (committed.read_failed && target == target_)
            return;
        // 설정이 같아도 한 줄 칸과 여러 줄 칸 사이를 오가면 키보드를 다시 세운다 — Enter 단추의 뜻이 바뀐다.
        if (configure && committed.read_failed == false && (options_ != options || configured_multiline_ != committed.multiline))
        {
            options_ = options;
            configured_multiline_ = committed.multiline;
            if (platform_.configure)
            {
                platform_.configure(options);
                if (host_->focused_text_target() != target)
                    return;
                // 초점이 옮겨 가면 아래에서 새 칸을 붙든 뒤에 읽는다.
                if (target == target_)
                {
                    committed = host_->committed_document();
                    if (committed.read_failed)
                        return;
                }
            }
        }
        if (target != target_)
        {
            // 초점이 옮겨 간다. 조합 중이었으면 옛 칸에 확정한다.
            if (target.has_value() && committed.read_failed == false)
            {
                host_->retain_ime_target();
                committed = host_->committed_document();
            }
            // 새 칸이 답하지 않으면 이전 칸의 글을 남기지 않는다. 다음 동기화 때 새 칸에 다시 붙인다.
            const bool had_target { target_.has_value() };
            target_ = committed.read_failed ? std::nullopt : target;
            edit_wake_.reset();
            pending_edits_.clear();
            released_.clear();
            overlay_.end();
            over_limit_ = false;
            over_limit_reported_ = false;
            if (target_.has_value())
            {
                observed_ = std::move(committed);
                seen_sequence_ = observed_.applied_sequence;
                document_ = observed_;
                send(document_);
            }
            else if (had_target && committed.read_failed)
                send({});
            secret_ = target_.has_value() && observed_.secret;
            multiline_ = target_.has_value() && observed_.multiline;
            update_keyboard(target_.has_value() && observed_.read_only == false);
            return;
        }
        if (target_.has_value() == false)
            return;
        // 같은 칸이 암호 칸이 되거나 풀렸다 (앱이 설정을 바꿨다). 키보드가 떠 있으면 다시 세운다.
        if (committed.read_only == false && committed.secret != secret_)
        {
            secret_ = committed.secret;
            update_keyboard(keyboard_shown_);
            if (host_->focused_text_target() != target)
                return;
            committed = host_->committed_document();
            if (committed.read_failed)
                return;
        }
        if (committed.read_only)
        {
            const bool was_composing { composing_ };
            if (was_composing)
            {
                finish_composition();
                if (host_->focused_text_target() != target)
                    return;
                committed = host_->committed_document();
                if (committed.read_failed)
                    return;
            }
            edit_wake_.reset();
            const bool changed { was_composing || document_ != committed };
            seen_sequence_ = committed.applied_sequence;
            observed_ = committed;
            document_ = std::move(committed);
            pending_edits_.clear();
            overlay_.end();
            if (changed)
                send(document_);
            update_keyboard(false);
            return;
        }
        // 아래에서 시간이 끝낼 기다림으로 판정될 때만 다시 건다.
        edit_wake_.reset();
        multiline_ = committed.multiline;
        // **앱 쪽 글이 바뀌었을 때만** IME에 넘긴다. IME가 고친 글은 logic을 거쳐 돌아오는
        // 동안 앱의 글이 아직 옛것이다 — 그 사이에 옛 글을 넘기면 IME가 되돌아간다.
        //  - 돌아온 글이 IME의 것과 같으면 넘길 것이 없다. 다르면 앱이 따로 바꾼 것이다
        //    (하드웨어 키, 붙여넣기, 앱의 입력 거르기).
        const bool sent_edits { pending_edits_.empty() == false };
        // 답을 기다리다 IME의 글을 갈라 두기로 할 수도 있다.
        const bool waiting { overlay_.active() || awaiting_answer(committed, now) };
        if (overlay_.active())
        {
            follow_overlay(committed, now);
            return;
        }
        if (waiting)
            return;
        if (composing_)
        {
            // 바탕이 그대로면 조합을 이어 간다. caret만 움직인 것은 앱이 글을 바꾼 것이 아니다.
            if (committed.text == document_.text)
                return;
            // 앱의 글이 이긴다. 조합 글을 확정하면 앱이 바꾼 글을 덮으므로 버린다.
            discard_composition();
            observed_ = committed;
            document_ = std::move(committed);
            send(document_);
            if (platform_.restart)
                platform_.restart();
            return;
        }
        // 보낸 편집의 기다림이 끝났으면 앱의 글이 그대로여도 IME의 글과 견준다. 거절된 편집은 앱의 글을 바꾸지 않는다.
        if (committed == observed_ && sent_edits == false)
            return;
        observed_ = committed;
        if (committed == document_)
            return;
        document_ = std::move(committed);
        send(document_);
    }

    bool ime_session::awaiting_answer(const text_input_document& committed, const std::chrono::steady_clock::time_point now)
    {
        const std::uint64_t before { std::exchange(seen_sequence_, committed.applied_sequence) };
        if (pending_edits_.empty())
            return false;
        const auto take_answer = [&](const std::vector<composition_overlay::change>::iterator answered) {
            pending_edits_.erase(pending_edits_.begin(), answered + 1);
            seen_text_ = committed.text;
            answer_deadline_ = now + answer_wait;
        };
        const auto release_pending = [&] {
            for (const composition_overlay::change& edit : pending_edits_)
                released_.add(edit.sequence);
            pending_edits_.clear();
        };
        const std::uint64_t handled { host_->handled_ticket() };
        if (committed.applied_sequence != before)
        {
            const auto answered { std::ranges::find(pending_edits_, committed.applied_sequence, &composition_overlay::change::sequence) };
            if (answered != pending_edits_.end())
                // 앱이 앞에서부터 하나씩 답하는 중이다. 글이 보낸 것과 달라도(거르개) 남은 편집의 답을 기다린다.
                take_answer(answered);
            else if (released_.take(committed.applied_sequence))
                // 놓은 편집을 새 초안이 뒤늦게 처리했다. 그 뒤에 보낸 편집의 답은 아직이다.
                seen_text_ = committed.text;
            else
            {
                // 보낸 편집의 답이 아니다. 앱이 초안을 새로 지어 번호가 0으로 돌아갔거나 다른 초안을 보인다. 앞서 보낸
                // 편집의 번호는 이 초안에 오지 않을 수 있으므로 기다리지 않는다.
                release_pending();
                return false;
            }
        }
        else if (committed.applied_sequence == 0 && committed.text != seen_text_)
        {
            // 번호를 돌려주지 않는 앱이 밀린 편집을 하나씩 처리하는 중이다. 처리한 편집의 글이 왔으면 거기까지를 답으로 본다.
            for (auto answered { pending_edits_.end() }; answered != pending_edits_.begin();)
            {
                if (--answered; answered->ticket != 0 && answered->ticket <= handled && answered->text == committed.text)
                {
                    take_answer(answered);
                    break;
                }
            }
        }
        const bool untouched { committed.text == seen_text_ };
        // 뷰를 손으로 짓는 앱은 번호를 돌려주지 않는다. 글이 바뀌어 보낸 글과 같아진 것을 답으로 본다.
        if (committed.applied_sequence == 0 && untouched == false && committed.text == document_.text)
            pending_edits_.clear();
        if (pending_edits_.empty())
            return false;

        // 앱이 편집을 실은 메시지를 아직 처리하지 않았다. 번호가 0이어도 새로 지은 초안이 아니라 옛 글이다. 한도는 처리한 때부터 센다.
        if (untouched && pending_edits_.back().ticket > handled)
        {
            answer_deadline_ = now + answer_wait;
            return true;
        }
        // 앱이 처리하고도 글과 번호가 그대로다. 편집을 버렸거나 나중에 적용하거나, 번호가 0인 초안을 새로 지었다. 버렸거나 새로
        // 지었으면 바탕을 실은 확정은 거절되므로, 조합과 확정을 앱의 글 위에 지으며 답을 기다린다.
        if (untouched && pending_edits_.back().ticket != 0)
        {
            for (const composition_overlay::change& edit : pending_edits_)
                released_.add(edit.sequence);
            if (begin_overlay())
                return true;
        }
        // 마지막으로 본 글과 번호 그대로면 앱이 아직 처리하지 않은 것이다. 앱이 오래 멈춰도 이어 친 글을 지킨다.
        //  - 번호가 0이면 처리하고 새로 지은 초안도 똑같이 보인다. 새 초안이면 지금 조합은 이미 보낸 글 위에 서 있어 확정해도
        //    거절되므로, 아래의 한도까지만 기다린다.
        //  - 표를 알면 앱은 이미 처리했다. 번호를 옮기지 않고 버린 편집이면 답이 오지 않으므로 역시 한도까지만 기다린다.
        if (untouched && committed.applied_sequence != 0 && pending_edits_.back().ticket == 0)
            return true;
        // 답 없이 글이 바뀌었으면 편집의 답이 뒤따라올 수 있다. 한도가 지나면 앱의 글을 믿는다.
        if (now < answer_deadline_)
        {
            edit_wake_ = answer_deadline_;
            return true;
        }
        release_pending();
        return false;
    }

    void ime_session::note_key(const std::uint64_t ticket)
    {
        if (ticket == 0 || begin_overlay() == false)
            return;
        overlay_.note_input(ticket, std::chrono::steady_clock::now());
        edit_wake_ = overlay_.deadline();
    }

    void ime_session::note_input_report(const std::uint64_t ticket)
    {
        if (overlay_.active())
            overlay_.note_report(ticket, host_->posted_ticket());
    }

    void ime_session::note_posted_edit()
    {
        // 표를 모르는 host에서는 답이 왔는지 알 수 없다.
        if (const std::uint64_t posted { host_->posted_ticket() }; posted != 0 && begin_overlay())
            overlay_.note_posted(posted);
    }

    bool ime_session::begin_overlay()
    {
        // 초점을 옮기는 중이거나 IME와 주고받지 않는 칸이면 갈릴 것이 없다.
        if (focus_ticket_ != 0 || over_limit_ || target_.has_value() == false || target_ != host_->focused_text_target())
            return false;
        if (overlay_.active())
            return true;
        const text_input_document committed { host_->committed_document() };
        if (committed.read_only)
            return false;
        overlay_.begin(committed, document_, std::exchange(pending_edits_, {}));
        return true;
    }

    void ime_session::follow_overlay(const text_input_document& committed, const std::chrono::steady_clock::time_point now)
    {
        using step = composition_overlay::step;
        const step next { overlay_.follow(committed, host_->handled_ticket(), host_->posted_ticket(), now, composing_ ? &composed_ : nullptr) };
        edit_wake_ = overlay_.deadline();
        if (next == step::keep)
            return;
        if (next == step::redraw)
        {
            show_composition();
            return;
        }
        if (next == step::discard)
            discard_composition();
        const text_input_document ground { overlay_.ground() };
        if (overlay_.active())
            // 보낸 편집의 답은 아직이다. 그 편집까지 얹은 글을 넘기고 기다림은 이어 간다.
            overlay_.loaded();
        observed_ = committed;
        seen_sequence_ = committed.applied_sequence;
        const bool changed { document_ != ground };
        document_ = ground;
        if (changed || next == step::discard)
            send(document_);
        if (next == step::discard && platform_.restart)
            platform_.restart();
    }

    void ime_session::show_composition()
    {
        text_composition_event event {};
        event.target = *target_;
        event.text = composed_.text;
        event.caret = composed_.caret;
        event.composing_begin = composing_begin_;
        event.composing_end = composing_end_;
        event.composing = true;
        if (overlay_.active())
        {
            if (const auto placed { overlay_.place(composed_, composition_written_) }; placed.has_value())
            {
                event.text = placed->document.text;
                event.caret = placed->document.caret;
                event.composing_begin = placed->map(composing_begin_);
                event.composing_end = placed->map(composing_end_);
            }
        }
        host_->post_composition(std::move(event));
    }

    void ime_session::discard_composition()
    {
        if (composing_ == false)
            return;
        composing_ = false;
        text_composition_event clear {};
        clear.target = *target_;
        host_->post_composition(std::move(clear));
    }

    std::optional<text::text_change> ime_session::replacement_for(const text_input_document& before, const ime_state& state, const ime_span replaced) const noexcept
    {
        if (before.text == state.text)
            return std::nullopt;
        if (replaced.defined())
        {
            const auto begin { utf8_offset_from_utf16(before.text, replaced.start) };
            const auto end { utf8_offset_from_utf16(before.text, replaced.end) };
            if (utf16_offset_from_utf8(before.text, begin) == replaced.start && utf16_offset_from_utf8(before.text, end) == replaced.end)
                if (const auto range { text::replacement_at(before.text, state.text, begin, end) }; range.has_value())
                    return range;
        }
        const bool marked { state.composing.defined() && state.composing.start != state.composing.end };
        if (composing_ == false && marked == false)
            return std::nullopt;

        // 상태만 오는 입력기에서는 조합 안에서 선택한 일부만 바꾸거나 조합 뒤에서 Enter를 칠 수도 있다.
        const auto selected { text::selection_change(before.text, before.caret, before.anchor, state.text, utf8_offset_from_utf16(state.text, state.selection.end)) };
        if (composing_ && marked == false)
        {
            // 조합을 그대로 되풀이하고 끝에 줄바꿈을 붙인 경우는 붙여넣기로 본다. 조합 안의 caret에 넣은 글은 넓히지 않는다.
            const bool trailing_break {
                selected.has_value() && selected->removed == 0 && selected->offset == composing_end_
                && std::u8string_view { state.text }.substr(selected->offset, selected->inserted) == u8"\n"
            };
            if (selected.has_value() == false || trailing_break)
                if (const auto range { text::replacement_at(before.text, state.text, composing_begin_, composing_end_) }; range.has_value())
                    return range;
        }
        if (selected.has_value())
            return selected;
        if (marked)
        {
            // 새 조합 밖이 그대로이면 반대 방향으로 비교해 바꾸기 전 구간을 구할 수 있다.
            const auto begin { utf8_offset_from_utf16(state.text, state.composing.start) };
            const auto end { utf8_offset_from_utf16(state.text, state.composing.end) };
            if (const auto reverse { text::replacement_at(state.text, before.text, begin, end) }; reverse.has_value())
                return text::text_change { begin, reverse->inserted, reverse->removed };
        }
        return text::text_change_between(before.text, state.text);
    }

    void ime_session::accept(const ime_state& original, const ime_span replaced)
    {
        if (focus_ticket_ != 0 || target_ != host_->focused_text_target())
            return;
        if (host_->committed_document().read_only)
            return;
        if (target_.has_value() == false)
            return;
        // 상한을 넘는 칸의 IME 상태는 그 칸의 글이 아니다. 받아 덮으면 글이 사라진다.
        if (over_limit_)
            return;
        if (modified_utf8_size(original.text) > platform_.text_limit)
        {
            reject_oversized();
            return;
        }
        const text_input_document& before { composing_ ? composed_ : document_ };
        auto replacement { replacement_for(before, original, replaced) };
        // 여러 줄 칸은 IME가 넣은 줄 바꿈이 곧 글이다 (안드로이드의 여러 줄 EditText와 같다).
        if (multiline_)
        {
            accept_clean(original, replacement);
            return;
        }
        // 한 줄 칸이다. 새로 들어온 글에는 붙여넣기와 같은 규칙을 건다. IME가 완료 동작 대신 줄 바꿈 하나를 글로 넣으면
        // (키보드의 Enter) 그 글자를 걷어 내고 Enter로 보낸다. 다른 글과 함께 온 줄 바꿈은 붙여 넣은 것이라 확정하지 않는다.
        ime_state state { original };
        const single_line_change change { fit_single_line(before, state, replacement) };
        accept_clean(state, replacement);
        if (change == single_line_change::none)
            return;
        // IME의 글에서도 걷어 낸다. 다음 동기화가 같은 글이라 넘기지 않으므로 여기서 넘긴다.
        send(document_);
        if (change == single_line_change::enter && platform_.submit)
            platform_.submit();
    }

    void ime_session::reject_oversized()
    {
        if (focus_ticket_ != 0 || target_.has_value() == false || target_ != host_->focused_text_target())
            return;
        if (over_limit_ || host_->committed_document().read_only)
            return;
        const bool kept { finish_composition() };
        report_over_limit();
        if (kept)
            send(document_);
        else
            restore_dropped();
    }

    void ime_session::accept_clean(const ime_state& state, std::optional<text::text_change> replacement)
    {
        if (composing_)
        {
            auto combined { composition_replacement_ };
            if (replacement.has_value())
                text::extend_replacement(combined, *replacement);
            replacement = combined;
        }
        const std::size_t caret { utf8_offset_from_utf16(state.text, state.selection.end) };
        const std::size_t anchor { utf8_offset_from_utf16(state.text, state.selection.start) };
        if (state.composing.defined() && state.composing.start != state.composing.end)
        {
            composition_replacement_ = replacement;
            composed_ = text_input_document { state.text, caret, anchor };
            // 있던 글에 조합 구간만 씌우면 글도 선택도 그대로다. 고른 글과 같은 글을 다시 쳤으면 선택이 풀려 있다.
            composition_written_ = (composing_ && composition_written_) || composed_ != document_;
            composing_ = true;
            composing_begin_ = utf8_offset_from_utf16(state.text, state.composing.start);
            composing_end_ = utf8_offset_from_utf16(state.text, state.composing.end);
            show_composition();
            return;
        }

        const bool was_composing { composing_ };
        composing_ = false;
        const text_input_document document { state.text, caret, anchor };
        // 조합 없이 IME가 곧바로 쓴 글이거나 조합이 끝난 글이다. 확정된 글이므로 초안으로 보낸다.
        const bool kept { document == document_ || post_document(document, (was_composing && composition_written_) || document.text != document_.text, replacement) };
        if (was_composing)
        {
            text_composition_event clear {};
            clear.target = *target_;
            clear.composing = false;
            host_->post_composition(std::move(clear));
        }
        if (kept == false)
            restore_dropped();
    }

    ime_session::single_line_change ime_session::fit_single_line(const text_input_document& document, ime_state& state, std::optional<text::text_change>& replacement)
    {
        const std::u8string_view before { document.text };
        const std::u8string_view after { state.text };
        // 조합이나 선택을 대신한 글은 앞뒤가 같아도 모두 새 글이다. 구간을 모르더라도 caret 뒤의 글은 보존한다.
        const std::size_t caret { utf8_offset_from_utf16(after, state.selection.end) };
        const auto selected { replacement.has_value() ? replacement : text::selection_change(before, document.caret, document.anchor, after, caret) };
        std::size_t begin {};
        std::size_t end {};
        if (selected.has_value())
        {
            begin = selected->offset;
            end = begin + selected->inserted;
        }
        else
        {
            std::size_t tail { after.size() - caret };
            if (before.ends_with(after.substr(caret)) == false)
                tail = static_cast<std::size_t>(std::mismatch(after.rbegin(), after.rend(), before.rbegin(), before.rend()).first - after.rbegin());
            const std::u8string_view head { after.substr(0, after.size() - tail) };
            const std::u8string_view before_head { before.substr(0, before.size() - tail) };
            begin = static_cast<std::size_t>(std::mismatch(head.begin(), head.end(), before_head.begin(), before_head.end()).first - head.begin());
            end = head.size();
            while (end < after.size() && (static_cast<unsigned char>(after[end]) & 0xC0u) == 0x80u)
                ++end;
        }
        const std::u8string_view inserted { after.substr(begin, end - begin) };
        const std::size_t kept { single_line_paste_text(inserted).size() };
        if (kept == inserted.size())
            return single_line_change::none;
        // 새 글을 전부 걸러 내면 선택을 지운 편집도 거둔다. Enter도 앞의 글과 선택(조합 중이면 조합 글)을 확정한다.
        // 사용자가 직접 지운 편집은 새 글이 없어 위에서 그대로 받았다.
        if (kept == 0)
        {
            const bool enter { inserted == u8"\n" };
            state = state_of(document);
            replacement.reset();
            return enter ? single_line_change::enter : single_line_change::cut;
        }

        // 범위는 UTF-16 단위다. 버린 구간 뒤의 것은 그만큼 당기고 안의 것은 남긴 글의 끝에 둔다.
        const std::int32_t first { utf16_offset_from_utf8(after, begin + kept) };
        const std::int32_t removed { utf16_offset_from_utf8(after, end) - first };
        const auto shift = [&](const std::int32_t index) {
            return index <= first ? index : std::max(first, index - removed);
        };
        state.selection = { shift(state.selection.start), shift(state.selection.end) };
        // 다듬은 글은 확정한다. 조합을 남기면 그 글이 초안에 없는 채로 Enter가 가고, IME에 되넘기는 상태에는 조합 범위가 없다.
        state.composing = {};
        state.text.erase(begin + kept, end - begin - kept);
        if (replacement.has_value())
            replacement->inserted = kept;
        return single_line_change::cut;
    }

    void ime_session::detach()
    {
        focus_ticket_ = 0;
        finish_composition();
        target_.reset();
        pending_edits_.clear();
        overlay_.end();
        edit_wake_.reset();
        update_keyboard(false);
    }

    void ime_session::set_keyboard_visible(const bool visible) noexcept
    {
        keyboard_shown_ = visible;
    }

    void ime_session::request_keyboard()
    {
        if (target_.has_value() == false || keyboard_shown_)
            return;
        if (host_->committed_document().read_only == false)
            update_keyboard(true);
    }

    void ime_session::update_keyboard(const bool requested)
    {
        // 띄울지는 호출자가 방금 읽은 문서로 정한다. 여기서 다시 읽다 실패하면 키보드가 잘못 내려간다.
        const bool show { requested && over_limit_ == false };
        if (show == keyboard_shown_ && (show == false || secret_ == keyboard_secret_))
            return;
        keyboard_shown_ = show;
        keyboard_secret_ = secret_;
        if (platform_.show_keyboard)
            platform_.show_keyboard(show, secret_);
    }

    bool ime_session::composing() const noexcept
    {
        return composing_;
    }

    std::optional<text_input_target> ime_session::target() const noexcept
    {
        return target_;
    }

    bool ime_session::finish_composition()
    {
        if (composing_ == false || target_.has_value() == false)
            return true;
        composing_ = false;
        // 조합 중이던 글을 그대로 확정한다 (TSF가 초점 상실에서 하는 것과 같다).
        const bool kept { post_document(composed_, composition_written_, composition_replacement_) };
        text_composition_event clear {};
        clear.target = *target_;
        clear.composing = false;
        host_->post_composition(std::move(clear));
        return kept;
    }

    void ime_session::commit_composition()
    {
        if (composing_ == false)
            return;
        if (finish_composition())
            send(document_);
        else
            restore_dropped();
    }

    void ime_session::restore_dropped()
    {
        send(document_);
        if (platform_.restart)
            platform_.restart();
    }

    bool ime_session::post_document(const text_input_document& document, const bool written, const std::optional<text::text_change> replacement)
    {
        // 앞서 물은 답과 다를 수 있다. 보내지 않을 글을 `document_`로 삼으면 다음 확정이 앱에 없는 바탕을 싣고 가 거절된다.
        if (host_->committed_document().read_only)
            return false;
        const text_input_document base { std::exchange(document_, document) };
        const std::uint64_t sequence { edit_sequence.fetch_add(1, std::memory_order_relaxed) + 1 };
        if (overlay_.active())
        {
            std::optional<text_edit_request> edit { overlay_.commit(document, sequence, written, replacement) };
            if (edit.has_value() == false)
                return true;
            edit->target = *target_;
            host_->post_edit(std::move(*edit));
            overlay_.note_sent(host_->posted_ticket());
            return true;
        }
        text_edit_request edit {};
        edit.target = *target_;
        edit.command = text::text_edit_command::replace_all;
        edit.text = document.text;
        edit.offset = document.caret;
        edit.anchor = document.anchor;
        edit.sequence = sequence;
        // 기다리는 편집이 없으면 IME의 바탕이 곧 마지막으로 본 앱의 글이다.
        if (pending_edits_.empty())
            seen_text_ = base.text;
        edit.base = std::make_shared<const std::u8string>(base.text);
        if (base.text != document.text)
            edit.replacement = replacement;
        composition_overlay::change change {};
        change.kind = composition_overlay::change::action::replace;
        change.text = edit.text;
        change.caret = edit.offset;
        change.anchor = document.anchor;
        change.base = edit.base;
        change.sequence = sequence;
        pending_edits_.push_back(std::move(change));
        answer_deadline_ = std::chrono::steady_clock::now() + answer_wait;
        host_->post_edit(std::move(edit));
        pending_edits_.back().ticket = host_->posted_ticket();
        return true;
    }

    void ime_session::report_over_limit()
    {
        if (platform_.over_limit && target_.has_value())
            platform_.over_limit(*target_);
    }

    void ime_session::send(const text_input_document& document)
    {
        if (platform_.set_state == nullptr)
            return;
        if (modified_utf8_size(document.text) > platform_.text_limit)
        {
            if (over_limit_ == false)
            {
                over_limit_ = true;
                // 앞 칸의 글이나 이 칸의 옛 글을 IME에 남기지 않는다.
                platform_.set_state({});
                update_keyboard(false);
            }
            if (over_limit_reported_ == false && document.read_only == false)
            {
                over_limit_reported_ = true;
                report_over_limit();
            }
            return;
        }
        over_limit_ = false;
        over_limit_reported_ = false;
        platform_.set_state(state_of(document));
    }
}

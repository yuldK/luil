#include "win32/win32_tsf_input.h"

#include "host/composition_overlay.h"
#include "luil/text/text_edit.h"
#include "luil/text/utf8_text.h"
#include "text/selection_change.h"
#include "win32/utf8.h"

#include <imm.h>
#include <msctf.h>
#include <olectl.h>
#include <textstor.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <iterator>
#include <new>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace luil::win32 {
    namespace {
        // 한 codepoint가 UTF-16에서 차지하는 코드 단위 수다.
        // BMP 밖이면 2다 (surrogate 쌍).
        [[nodiscard]] long utf16_units(const char32_t codepoint) noexcept
        {
            return codepoint >= 0x10000u ? 2 : 1;
        }
    }

    long acp_length(const std::u8string_view text) noexcept
    {
        return acp_from_utf8(text, text.size());
    }

    long acp_from_utf8(const std::u8string_view text, const std::size_t byte_offset) noexcept
    {
        const std::size_t limit { byte_offset < text.size() ? byte_offset : text.size() };
        long acp { 0 };
        std::size_t offset { 0 };
        while (offset < limit)
        {
            const text::utf8_decoded decoded { text::utf8_decode(text, offset) };
            acp += utf16_units(decoded.codepoint);
            offset += decoded.length;
        }
        return acp;
    }

    std::size_t utf8_from_acp(const std::u8string_view text, const long acp) noexcept
    {
        if (acp <= 0)
            return 0;
        long remaining { acp };
        std::size_t offset { 0 };
        while (offset < text.size())
        {
            const text::utf8_decoded decoded { text::utf8_decode(text, offset) };
            const long units { utf16_units(decoded.codepoint) };
            if (remaining < units)
                // surrogate 쌍 한가운데를 가리켰다.
                // 그 문자의 시작으로 되돌린다.
                return offset;
            remaining -= units;
            offset += decoded.length;
            if (remaining == 0)
                return offset;
        }
        return text.size();
    }

    namespace {
        // 초점이나 창을 다시 세워도 옛 편집의 완료와 겹치지 않는다.
        std::atomic<std::uint64_t> edit_sequence { 0 };

        // 그림자 문서를 UTF-16으로 옮긴 사본이다.
        // TSF는 ACP(UTF-16)로만 말하므로 읽기·쓰기마다 변환하지 않도록 함께 들고 다닌다.
        [[nodiscard]] std::wstring to_utf16(const std::u8string_view text)
        {
            utf_conversion_result<std::wstring> converted { utf8_to_utf16(text) };
            if (converted.value.has_value())
                return std::move(*converted.value);
            // 앱의 글에 잘못된 바이트가 섞였다. `acp_length`가 세는 대로 바이트마다 대체 글자를 둔다. 빈 글로 답하면
            // TIP이 아는 길이와 읽은 글이 어긋난다.
            std::wstring replaced {};
            for (std::size_t offset { 0 }; offset < text.size();)
            {
                const text::utf8_decoded decoded { text::utf8_decode(text, offset) };
                offset += decoded.length;
                if (utf16_units(decoded.codepoint) == 2)
                {
                    const char32_t value { decoded.codepoint - 0x10000u };
                    replaced.push_back(static_cast<wchar_t>(0xD800u + (value >> 10)));
                    replaced.push_back(static_cast<wchar_t>(0xDC00u + (value & 0x3FFu)));
                }
                else
                    replaced.push_back(static_cast<wchar_t>(decoded.codepoint));
            }
            return replaced;
        }

        // TIP이 넣으라고 준 글을 UTF-8로 옮긴다.
        //  - 옮기지 못하면(짝 없는 surrogate 등) 문서를 건드리기 전에 이 답으로 거절한다. 빈 글로 바꿔 넣으면 고른 글만
        //    지워지고, TSF에는 받은 길이만큼 들어갔다고 알리게 되어 TIP과 문서의 자리가 어긋난다.
        [[nodiscard]] HRESULT read_inserted_text(const WCHAR* const text, const ULONG length, std::u8string& inserted)
        {
            if (text == nullptr && length != 0)
                return E_INVALIDARG;
            utf_conversion_result<std::u8string> converted { utf16_to_utf8(length != 0 ? std::wstring_view { text, length } : std::wstring_view {}) };
            if (converted.value.has_value() == false)
                return converted.error.has_value() && converted.error->kind == utf_conversion_error_kind::invalid_input ? E_INVALIDARG : E_FAIL;
            inserted = std::move(*converted.value);
            return S_OK;
        }

        // 글자 경로로 그림자에 먼저 넣은 글자 하나다.
        struct typed_character
        {
            // 그림자의 바탕에서 있는 자리다.
            std::size_t offset { 0 };
            // 넣은 차례다. 1부터 센다.
            std::uint64_t order { 0 };
        };

        // `answer`가 `sent`에서 `typed`의 글자만 빠진 글인가다. 앱의 필터가 글자 경로의 글자를 버린 답이다.
        [[nodiscard]] bool drops_only_typed(const std::u8string_view sent, const std::u8string_view answer, const std::span<const typed_character> typed)
        {
            // `sent`의 앞부분이 `answer`의 어디까지와 맞을 수 있는가다. 이웃한 같은 글자 가운데 어느 것이 빠졌는지 알 수 없어 모두 든다.
            std::vector<std::size_t> matched { 0 };
            std::vector<std::size_t> next {};
            for (std::size_t at { 0 }; at < sent.size() && matched.empty() == false;)
            {
                const std::u8string_view bytes { sent.substr(at, text::utf8_decode(sent, at).length) };
                const bool droppable { std::ranges::find(typed, at, &typed_character::offset) != typed.end() };
                next.clear();
                for (const std::size_t length : matched)
                {
                    if (droppable)
                        next.push_back(length);
                    if (answer.substr(length).starts_with(bytes))
                        next.push_back(length + bytes.size());
                }
                std::ranges::sort(next);
                next.erase(std::ranges::unique(next).begin(), next.end());
                matched.swap(next);
                at += bytes.size();
            }
            return std::ranges::find(matched, answer.size()) != matched.end();
        }

        // `before`가 `after`로 바뀐 뒤의 자리로 글자들을 옮긴다. 지워진 글자는 뺀다. `caret`은 바뀐 곳의 끝이다.
        void follow_change(std::vector<typed_character>& typed, const std::u8string_view before, const std::u8string_view after, const std::size_t caret)
        {
            if (typed.empty())
                return;
            // caret 뒤가 앞 글의 꼬리와 같으면 거기까지가 그대로인 글이다. 넣은 글이 이웃한 글과 같아도 자리가 밀리지 않는다.
            std::size_t tail { after.size() - std::min(caret, after.size()) };
            if (before.ends_with(after.substr(after.size() - tail)) == false)
                tail = static_cast<std::size_t>(std::mismatch(after.rbegin(), after.rend(), before.rbegin(), before.rend()).first - after.rbegin());
            const std::u8string_view old_head { before.substr(0, before.size() - tail) };
            const std::u8string_view new_head { after.substr(0, after.size() - tail) };
            std::size_t head { static_cast<std::size_t>(std::ranges::mismatch(old_head, new_head).in1 - old_head.begin()) };
            while (head > 0 && head < before.size() && (static_cast<unsigned int>(before[head]) & 0xC0u) == 0x80u)
                --head;
            std::erase_if(typed, [&](const typed_character& character) { return character.offset >= head && character.offset < old_head.size(); });
            for (typed_character& character : typed)
            {
                if (character.offset >= old_head.size())
                    character.offset = character.offset - old_head.size() + new_head.size();
            }
        }

        // TSF가 부르는 메서드의 몸을 부르고 예외를 HRESULT로 바꾼다. C++ 예외는 COM 경계를 넘지 못한다.
        //  - 앱의 함수가 던진 것은 host가 부르는 자리에서 거두고 진단을 남긴다 (`surface_tsf_host`). 여기까지 오는 것은 글을
        //    담다 난 메모리 부족이라, 진단을 지을 메모리도 믿을 수 없어 답으로만 알린다.
        template<typename body_type>
        [[nodiscard]] HRESULT guarded(body_type&& body) noexcept
        {
            try
            {
                return body();
            }
            catch (const std::bad_alloc&)
            {
                return E_OUTOFMEMORY;
            }
            catch (...)
            {
                return E_FAIL;
            }
        }

        // `ITextStoreACP2` 구현이다.
        // 그림자 문서를 TSF에 열어 주고, TSF가 쓴 결과를 session이 logic으로 흘려보낸다.
        //
        // 문서 하나만 산다.
        //  - 초점이 옮겨 가면 session이 내용을 갈아 끼우고 sink에 알린다.
        class text_store final
            : public ITextStoreACP2
            , public ITfContextOwnerCompositionSink
        {
        public:
            explicit text_store(tsf_host& host) noexcept
                : host_ { &host }
            {
            }

            // --- IUnknown ---

            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
            {
                if (ppv == nullptr)
                    return E_INVALIDARG;
                *ppv = nullptr;
                if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITextStoreACP2))
                    *ppv = static_cast<ITextStoreACP2*>(this);
                else if (IsEqualIID(riid, IID_ITfContextOwnerCompositionSink))
                    *ppv = static_cast<ITfContextOwnerCompositionSink*>(this);
                else
                    return E_NOINTERFACE;
                AddRef();
                return S_OK;
            }

            ULONG STDMETHODCALLTYPE AddRef() override
            {
                return static_cast<ULONG>(references_.fetch_add(1, std::memory_order_relaxed) + 1);
            }

            ULONG STDMETHODCALLTYPE Release() override
            {
                const long remaining { references_.fetch_sub(1, std::memory_order_acq_rel) - 1 };
                if (remaining == 0)
                    delete this;
                return static_cast<ULONG>(remaining);
            }

            // --- 앱 쪽 창구 ---

            [[nodiscard]] const shadow_document& document() const noexcept
            {
                return document_;
            }

            [[nodiscard]] bool composing() const noexcept
            {
                return composing_;
            }

            [[nodiscard]] std::optional<text_input_target> target() const noexcept
            {
                return target_;
            }

            // 그림자가 아직 앱의 글을 딛고 있는가다. 거짓이면 앱이 글을 바꿨다.
            //  - 글만 견준다. caret만 움직인 것은 글을 바꾼 것이 아니다.
            [[nodiscard]] bool stands_on(const shadow_document& committed) const noexcept
            {
                return base_ != nullptr && committed.text == *base_;
            }

            // 앱의 글이 그림자의 바탕에서 글자 경로로 먼저 넣은 글자만 빠진 것인가다.
            //  - 앱의 필터가 그 글자를 버렸다. 조합 중에는 그림자에서 걷어 낼 수 없으므로 조합을 그대로 잇는다. 확정하면 그 글자가
            //    든 바탕으로 편집을 보내고, 초안이 같은 필터로 바탕을 다듬어 견준다 (`apply_text_edit`).
            [[nodiscard]] bool stands_on_dropped(const shadow_document& committed) const
            {
                return base_ != nullptr && typed_.empty() == false && drops_only_typed(*base_, committed.text, typed_);
            }

            // 보낸 편집과 글자를 앱이 아직 처리하지 않았는가다. 그동안의 `committed`는 앞선 입력까지만 실린 옛 글이다.
            //  - 앱이 한도보다 오래 멈춰도 마지막으로 본 글과 번호 그대로면 앱이 바꾼 것이 아니다. 한도에서 놓으면 이어 친
            //    음절이 옛 글 위에 서서 모두 거절되므로, 앱이 답하거나 다른 글을 실을 때까지 기다린다.
            [[nodiscard]] bool awaiting_input(const shadow_document& committed, const std::chrono::steady_clock::time_point now)
            {
                if (committed.applied_sequence != 0)
                    acknowledges_ = true;
                // 먼저 넣은 글자까지 앱의 글이 되었다. 그 뒤에 글자가 빠지면 앱이 바꾼 것이다.
                if (stands_on(committed))
                    typed_.clear();
                // 번호 있는 편집까지 답한 글이다. 돌아온 글이 이것이면 뒤의 글자는 아직이다.
                std::shared_ptr<const std::u8string> answered_text { seen_text_ };
                if (pending_.empty() == false && committed.applied_sequence != seen_sequence_)
                {
                    const auto answered { std::ranges::find(pending_, committed.applied_sequence, &pending_input::sequence) };
                    if (answered == pending_.end() && released_.take(committed.applied_sequence))
                    {
                        // 놓은 편집을 새 초안이 뒤늦게 처리했다. 그 뒤에 보낸 편집의 답은 아직이다.
                        seen_text_ = std::make_shared<const std::u8string>(committed.text);
                        answered_text = seen_text_;
                    }
                    else if (committed.applied_sequence == 0 || answered == pending_.end())
                    {
                        // 이 문서에 보낸 편집의 답이 아니다. 앱이 초안을 새로 지어 번호가 0으로 돌아갔거나 다른 초안을 보인다.
                        // 앞서 보낸 편집의 번호는 이 초안에 오지 않을 수 있으므로 기다리지 않는다.
                        //  - 새 초안이 뒤이은 편집까지 처리했으면 그 번호가 와서 아래의 답으로 읽힌다.
                        //  - 앞선 초안의 번호도 0이었으면 아직 처리하지 않은 것과 구별되지 않는다. 한도까지만 기다린다.
                        release_pending();
                    }
                    else
                    {
                        // 앱이 앞에서부터 하나씩 답하는 중이다. 글이 보낸 것과 달라도(거르개) 남은 입력의 답을 기다린다.
                        answer_time_ = now - answered->sent;
                        answered_text = answered->text;
                        take_answer(answered + 1, committed, now);
                    }
                }
                seen_sequence_ = committed.applied_sequence;
                // 글자에는 번호가 없다. 그 글자까지 들어간 글이 온 것을 처리로 본다.
                if (pending_.empty() == false && committed.text != *answered_text)
                    for (auto typed { pending_.begin() }; typed != pending_.end() && typed->sequence == 0; ++typed)
                        if (committed.text == *typed->text)
                        {
                            take_answer(typed + 1, committed, now);
                            break;
                        }
                // 번호를 돌려주지 않는 앱이 밀린 편집을 하나씩 처리하는 중이다. 처리한 편집의 글이 왔으면 거기까지를 답으로 본다.
                if (acknowledges_ == false && pending_.empty() == false && committed.text != *seen_text_)
                {
                    for (std::size_t index { pending_.size() }; index-- > 0;)
                    {
                        if (const std::uint64_t ticket { pending_[index].sent_change.ticket }; ticket != 0 && ticket <= host_->handled_ticket() && *pending_[index].text == committed.text)
                        {
                            take_answer(pending_.begin() + static_cast<std::ptrdiff_t>(index) + 1, committed, now);
                            break;
                        }
                    }
                }
                // 뷰를 손으로 짓는 앱은 번호를 돌려주지 않는다. 보낸 글이 그대로 돌아온 것을 처리로 본다.
                //  - 비운 조합의 확정처럼 글이 처음과 같은 편집은 처리하기 전에도 그렇게 보인다. 표를 알면 처리한 뒤에만 본다. 먼저
                //    놓으면 뒤늦게 온 그 편집의 번호를 새 초안으로 읽어 이어 친 음절을 버린다.
                if (acknowledges_ == false && stands_on(committed) && (pending_.empty() || pending_.back().sent_change.ticket <= host_->handled_ticket()))
                    pending_.clear();
                if (pending_.empty())
                    return false;

                const bool untouched { committed.text == *seen_text_ };
                const bool in_time { now < pending_deadline_ };
                // 앱이 편집을 실은 메시지를 아직 처리하지 않았다. 번호가 0이어도 새로 지은 초안이 아니라 옛 글이다.
                const bool unhandled { pending_.back().sent_change.ticket > host_->handled_ticket() };
                // 앱이 처리하고도 글과 번호가 그대로다. 편집을 버렸거나 나중에 적용하거나, 번호가 0인 초안을 새로 지었다. 버렸거나 새로
                // 지었으면 바탕을 실은 확정은 거절되므로, 조합과 확정을 앱의 글 위에 지으며 답을 기다린다.
                if (untouched && unhandled == false && pending_.back().sent_change.ticket != 0)
                {
                    for (const pending_input& input : pending_)
                        released_.add(input.sequence);
                    if (begin_overlay())
                        return true;
                }
                if (unhandled || handled_since_.has_value() == false)
                    handled_since_ = now;
                bool waits { false };
                if (awaiting_only_characters())
                    // 앱이 버린 글자일 수도 있다. 조합 중에는 글이 바뀔 때까지 두고, 아니면 한도에서 앱의 글로 돌아간다.
                    waits = untouched && (composing_ || in_time);
                else
                {
                    // 번호를 돌려주지 않는 앱에서는 조합 중에만 기다린다. 조합이 없을 때도 기다리면 앱이 고친 글이 늦게
                    // 실린다. 글자가 함께 가는 중이면 글이 그대로인 동안은 기다린다. 놓으면 다음 음절이 그 글자를 잃는다.
                    const bool typed { std::ranges::find(pending_, std::uint64_t { 0 }, &pending_input::sequence) != pending_.end() };
                    // 번호가 0이면 편집을 버린 것과 새로 지은 초안도 그대로인 것처럼 보인다. 그때는 한도를 지킨다.
                    waits = (untouched && committed.applied_sequence != 0)
                        || (in_time && (acknowledges_ || composing_ || (typed && untouched)));
                    // 표를 알면 시간 대신 앱이 처리했는지를 본다. 처리하고도 번호를 옮기지 않았으면 한도까지만 기다린다.
                    if (untouched && pending_.back().sent_change.ticket != 0)
                        waits = unhandled || now < *handled_since_ + tsf_input_session::acknowledge_wait;
                }
                // 글이 그대로인 동안 앱의 처리를 기다리는 것은 시간으로 끝나지 않는다.
                if (awaiting_only_characters())
                    wait_end_ = composing_ ? std::nullopt : std::optional { pending_deadline_ };
                else if (untouched && pending_.back().sent_change.ticket != 0)
                    wait_end_ = unhandled ? std::nullopt : std::optional { *handled_since_ + tsf_input_session::acknowledge_wait };
                else
                    wait_end_ = untouched && committed.applied_sequence != 0 ? std::nullopt : std::optional { pending_deadline_ };
                if (waits == false)
                    release_pending();
                return waits;
            }

            // 시간으로 끝나는 기다림의 끝이다.
            [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> wait_deadline() const noexcept
            {
                if (overlay_.active())
                    return overlay_.deadline();
                return pending_.empty() ? std::nullopt : wait_end_;
            }

            // 답을 기다리는 것이 글자 경로의 글자뿐인가다.
            [[nodiscard]] bool awaiting_only_characters() const noexcept
            {
                return pending_.empty() == false && std::ranges::all_of(pending_, [](const pending_input& input) { return input.sequence == 0; });
            }

            // 입력기가 먹지 않은 입력이 `ticket`을 달고 앱으로 갔다. 결과를 모르므로 답이 올 때까지 조합과 확정을 앱의 글 위에
            // 짓는다 (`composition_overlay`).
            void note_input(const std::uint64_t ticket)
            {
                if (ticket == 0 || begin_overlay() == false)
                    return;
                overlay_.note_input(ticket, std::chrono::steady_clock::now());
            }

            // UI thread가 글을 바꾸는 메시지를 앱에 곧바로 보냈다.
            void note_posted_edit()
            {
                // 표를 모르는 host에서는 답이 왔는지 알 수 없다.
                if (const std::uint64_t posted { host_ != nullptr ? host_->posted_ticket() : 0 }; posted != 0 && begin_overlay())
                    overlay_.note_posted(posted);
            }

            void note_input_report(const std::uint64_t ticket)
            {
                if (overlay_.active())
                    overlay_.note_report(ticket, host_->posted_ticket());
            }

            // 문서가 앱의 글과 갈려 있을 수 있다.
            [[nodiscard]] bool overlaid() const noexcept
            {
                return overlay_.active();
            }

            // 갈려 있는 동안 앱의 글을 다시 본다. 조합을 버려야 하면 참이다. 부른 쪽이 조합을 끝낸 뒤 `load_ground`를 부른다.
            [[nodiscard]] bool follow(const shadow_document& committed, const std::chrono::steady_clock::time_point now)
            {
                switch (overlay_.follow(committed, host_->handled_ticket(), host_->posted_ticket(), now, composing_ ? &document_ : nullptr, typed_new_text()))
                {
                case composition_overlay::step::keep:
                    return false;
                case composition_overlay::step::redraw:
                    publish();
                    // 조합이 옮겨 갔다. 후보 창의 자리를 다시 묻게 한다.
                    if (sink_ != nullptr && (sink_mask_ & TS_AS_LAYOUT_CHANGE) == TS_AS_LAYOUT_CHANGE)
                        static_cast<void>(sink_->OnLayoutChange(TS_LC_CHANGE, 0));
                    return false;
                case composition_overlay::step::discard:
                    return true;
                case composition_overlay::step::load:
                    load_ground();
                    return false;
                }
                return false;
            }

            // 조합이 없다. 앱의 글을 TIP의 문서에 싣는다.
            void load_ground()
            {
                shadow_document ground { overlay_.ground() };
                if (overlay_.active())
                {
                    // 보낸 편집의 답은 아직이다. 그 편집까지 얹은 글을 싣고 기다림은 이어 간다.
                    overlay_.loaded();
                    replace_document(std::move(ground));
                }
                else if (ground == document_)
                {
                    document_.applied_sequence = ground.applied_sequence;
                    adopt_base();
                }
                else
                    reset_document(target_, std::move(ground));
            }

            // 창의 글자 경로로 간 글자를 그림자에 먼저 넣는다. controller가 그 글자로 내는 편집과 같은 함수로 고친다.
            //  - `ticket`은 그 글자에 단 표다. 표가 있으면 앱이 처리한 것을 표로 알고, 0이면 글과 시간으로 짐작한다.
            void type(const char32_t character, const std::uint64_t ticket)
            {
                note_input(ticket);
                // 아직 답하지 않은 글자마다 글의 사본을 든다. 멈춘 앱에 키를 눌러 두어도 끝없이 쌓지 않고, 넘친 글자는 앞 글자와
                // 합친다. 합친 글자의 앞부분만 돌아온 글은 앱이 나머지를 버린 답과 똑같이 보여 조합이 그대로 선다
                // (`stands_on_dropped`). 지우는 글자를 합쳤으면 가려내지 못한다. 표를 아는 host는 이 길을 지나지 않는다.
                constexpr std::size_t pending_limit { 32 };
                // 글자를 받지 않는 문서와, TIP이 문서를 쥔 동안에는 건드리지 않는다.
                if (target_.has_value() == false || document_.read_only || composing_ || lock_flags_ != 0)
                    return;

                text::text_edit_state draft {};
                draft.text = document_.text;
                draft.caret = document_.caret;
                draft.anchor = document_.anchor;
                if (character == U'\b')
                    text::text_edit_backspace(draft);
                else if (character == 0x7Fu)
                    text::text_edit_delete_word_left(draft);
                else if (character >= U' ')
                    text::text_edit_insert(draft, text::text_edit_encode_utf8(character));
                if (draft.text == document_.text)
                    return;
                if (overlay_.active())
                {
                    shadow_document typed { document_ };
                    typed.text = std::move(draft.text);
                    typed.caret = draft.caret;
                    typed.anchor = draft.anchor;
                    overlay_.note_character(character, ticket, typed);
                    replace_document(std::move(typed));
                    return;
                }
                follow_change(typed_, document_.text, draft.text, draft.caret);
                if (character >= U' ' && character != 0x7Fu)
                    typed_.push_back({ draft.caret - text::text_edit_encode_utf8(character).size(), ++typed_count_ });

                const auto now { std::chrono::steady_clock::now() };
                if (pending_.empty())
                    seen_text_ = base_;
                base_ = std::make_shared<const std::u8string>(draft.text);
                if (pending_.size() >= pending_limit && pending_.back().sequence == 0)
                    pending_.back() = { 0, base_, now, {}, typed_count_ };
                else
                    pending_.push_back({ 0, base_, now, {}, typed_count_ });
                if (awaiting_only_characters())
                {
                    pending_deadline_ = now + character_wait();
                    wait_end_ = pending_deadline_;
                }

                const long old_length { acp_length(document_.text) };
                document_.text = std::move(draft.text);
                document_.caret = draft.caret;
                document_.anchor = draft.anchor;
                rest_ = document_;
                notify_replaced(old_length);
            }

            // 조합을 버리는 동안에는 아무것도 확정해 보내지 않는다. TSF가 조합을 끝내며 부르는 callback도 게시를 낸다.
            void begin_discard() noexcept
            {
                discarding_ = true;
            }

            // TSF가 조합을 끝내지 못했으면 여기서 조합 표시만 거둔다. 이어서 `reset_document`가 조합 글을 앱의 글로 바꾼다.
            void end_discard()
            {
                if (std::exchange(composing_, false))
                {
                    composing_begin_ = 0;
                    composing_end_ = 0;
                    clear_composition_view();
                }
                clear_changes();
                discarding_ = false;
            }

            // 초점이 옮겨 갔거나 logic이 새 글을 게시했다.
            // 조합 중에는 부르지 않는다.
            void reset_document(const std::optional<text_input_target> target, shadow_document document)
            {
                const long old_length { acp_length(document_.text) };
                const bool status_changed { document_.read_only != document.read_only };
                if (std::exchange(target_, target) != target)
                    released_.clear();
                document_ = std::move(document);
                adopt_base();

                // sink가 mask로 청약한 알림만 보낸다.
                if (sink_ != nullptr && status_changed && (sink_mask_ & TS_AS_STATUS_CHANGE) == TS_AS_STATUS_CHANGE)
                    static_cast<void>(sink_->OnStatusChange(document_.read_only ? TS_SD_READONLY : 0));
                notify_replaced(old_length);
            }

            // 조합이 없는 동안 글과 선택만 바꾼다. 같으면 TIP에 알리지 않는다.
            void replace_document(shadow_document document)
            {
                clear_changes();
                if (document == document_)
                    return;
                const long old_length { acp_length(document_.text) };
                document_ = std::move(document);
                notify_replaced(old_length);
            }

            // 그림자의 글이 곧 앱의 글이다. 기다리던 것을 모두 놓는다.
            void adopt_base()
            {
                base_ = std::make_shared<const std::u8string>(document_.text);
                rest_ = document_;
                pending_.clear();
                typed_.clear();
                handled_since_.reset();
                overlay_.end();
                seen_sequence_ = document_.applied_sequence;
                // 새 문서가 앞 문서의 게시 대기를 대신한다. 남기면 다음 lock이 이 칸에 replace_all을 보낸다.
                clear_changes();
            }

            // 글과 선택이 바깥에서 바뀐 것을 TIP에 알린다.
            void notify_replaced(const long old_length)
            {
                if (sink_ == nullptr)
                    return;
                if ((sink_mask_ & TS_AS_TEXT_CHANGE) == TS_AS_TEXT_CHANGE)
                {
                    TS_TEXTCHANGE change {};
                    change.acpStart = 0;
                    change.acpOldEnd = old_length;
                    change.acpNewEnd = acp_length(document_.text);
                    static_cast<void>(sink_->OnTextChange(0, &change));
                }
                if ((sink_mask_ & TS_AS_SEL_CHANGE) == TS_AS_SEL_CHANGE)
                    static_cast<void>(sink_->OnSelectionChange());
                if ((sink_mask_ & TS_AS_LAYOUT_CHANGE) == TS_AS_LAYOUT_CHANGE)
                    static_cast<void>(sink_->OnLayoutChange(TS_LC_CHANGE, 0));
            }

            // 편집 session이 끝날 때마다 결과를 logic에 보낸다.
            void publish()
            {
                if (host_ == nullptr || target_.has_value() == false || discarding_)
                    return;
                if (document_.read_only)
                {
                    // 읽기 전용으로 바뀐 뒤 끝난 조합은 보내지 않는다. 대기를 남기면 쓰기가 풀린 뒤 늦게 나간다.
                    clear_changes();
                    return;
                }

                if (composing_)
                {
                    text_composition_event intent {};
                    intent.target = *target_;
                    intent.text = document_.text;
                    intent.caret = document_.caret;
                    intent.composing_begin = utf8_from_acp(document_.text, composing_begin_);
                    intent.composing_end = utf8_from_acp(document_.text, composing_end_);
                    intent.composing = true;
                    if (const std::optional<composition_overlay::placement> placed { placement() }; placed.has_value())
                    {
                        intent.text = placed->document.text;
                        intent.caret = placed->document.caret;
                        intent.composing_begin = placed->map(intent.composing_begin);
                        intent.composing_end = placed->map(intent.composing_end);
                    }
                    host_->post_composition(std::move(intent));
                    return;
                }

                if (dirty_ == false)
                    return;
                dirty_ = false;
                const bool written { typed_new_text() };
                const auto replacement { std::exchange(replacement_, std::nullopt) };
                converting_ = false;

                if (overlay_.active())
                {
                    std::optional<text_edit_request> edit { overlay_.commit(document_, edit_sequence.fetch_add(1, std::memory_order_relaxed) + 1, written, replacement) };
                    if (edit.has_value() == false)
                        return;
                    edit->target = *target_;
                    host_->post_edit(std::move(*edit));
                    overlay_.note_sent(host_->posted_ticket());
                    return;
                }

                // 선택만 바뀐 잠금에서도 두 끝점을 함께 보내야 앱이 방향까지 복원한다.
                text_edit_request edit {};
                edit.target = *target_;
                edit.command = text::text_edit_command::replace_all;
                edit.text = document_.text;
                edit.offset = document_.caret;
                edit.anchor = document_.anchor;
                edit.sequence = edit_sequence.fetch_add(1, std::memory_order_relaxed) + 1;
                edit.base = std::exchange(base_, std::make_shared<const std::u8string>(document_.text));
                // 원문으로 돌아온 조합은 선택만 옮긴 것과 같다. 필터에 다시 넣지 않는다.
                if (replacement.has_value() && *edit.base != edit.text)
                    edit.replacement = replacement;
                follow_change(typed_, *edit.base, document_.text, document_.caret);
                // 기다리는 입력이 없으면 그림자의 바탕이 곧 마지막으로 본 앱의 글이다.
                if (pending_.empty())
                    seen_text_ = edit.base;
                const auto now { std::chrono::steady_clock::now() };
                composition_overlay::change change {};
                change.kind = composition_overlay::change::action::replace;
                change.text = edit.text;
                change.caret = edit.offset;
                change.anchor = document_.anchor;
                change.base = edit.base;
                change.sequence = edit.sequence;
                pending_.push_back({ edit.sequence, base_, now, std::move(change), typed_count_ });
                pending_deadline_ = now + tsf_input_session::acknowledge_wait;
                handled_since_.reset();
                rest_ = document_;
                host_->post_edit(std::move(edit));
                pending_.back().sent_change.ticket = host_->posted_ticket();
                // 표를 알면 앱이 처리한 것을 본 때부터 센다.
                wait_end_ = pending_.back().sent_change.ticket == 0 ? std::optional { pending_deadline_ } : std::nullopt;
            }

            // 조합을 끝내며 확정된 글을 보낸다.
            // session이 초점 상실과 누름 앞에서 부른다.
            void finish_composition()
            {
                if (composing_ == false)
                    return;
                composing_ = false;
                composing_begin_ = 0;
                composing_end_ = 0;
                dirty_ = true;
                publish();
                clear_composition_view();
            }

            void clear_composition_view()
            {
                if (host_ == nullptr || target_.has_value() == false)
                    return;
                text_composition_event intent {};
                intent.target = *target_;
                intent.composing = false;
                host_->post_composition(std::move(intent));
            }

            // --- ITextStoreACP2 ---

            HRESULT STDMETHODCALLTYPE AdviseSink(REFIID riid, IUnknown* punk, const DWORD dwMask) override
            {
                if (punk == nullptr)
                    return E_INVALIDARG;
                if (IsEqualIID(riid, IID_ITextStoreACPSink) == false)
                    return TS_E_NOOBJECT;

                // COM 규칙상 같은 객체인지는 IUnknown QI 결과로만 잰다.
                IUnknown* identity { nullptr };
                if (FAILED(punk->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&identity))) || identity == nullptr)
                    return E_INVALIDARG;

                // 같은 sink의 재등록은 mask 갱신이다.
                if (identity == sink_identity_)
                {
                    identity->Release();
                    sink_mask_ = dwMask;
                    return S_OK;
                }
                // sink는 하나만 받는다.
                if (sink_identity_ != nullptr)
                {
                    identity->Release();
                    return CONNECT_E_ADVISELIMIT;
                }

                ITextStoreACPSink* sink { nullptr };
                if (FAILED(punk->QueryInterface(IID_ITextStoreACPSink, reinterpret_cast<void**>(&sink))) || sink == nullptr)
                {
                    identity->Release();
                    return E_INVALIDARG;
                }
                sink_ = sink;
                sink_identity_ = identity;
                sink_mask_ = dwMask;
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE UnadviseSink(IUnknown* punk) override
            {
                if (punk == nullptr)
                    return E_INVALIDARG;
                if (sink_identity_ == nullptr)
                    return CONNECT_E_NOCONNECTION;

                IUnknown* identity { nullptr };
                if (FAILED(punk->QueryInterface(IID_IUnknown, reinterpret_cast<void**>(&identity))) || identity == nullptr)
                    return CONNECT_E_NOCONNECTION;
                const bool registered { identity == sink_identity_ };
                identity->Release();
                // 등록한 sink만 자신을 뗄 수 있다.
                if (registered == false)
                    return CONNECT_E_NOCONNECTION;

                sink_->Release();
                sink_ = nullptr;
                sink_identity_->Release();
                sink_identity_ = nullptr;
                sink_mask_ = 0;
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE RequestLock(const DWORD dwLockFlags, HRESULT* phrSession) override
            {
                return guarded([&]() -> HRESULT {
                    if (phrSession == nullptr)
                        return E_INVALIDARG;
                    if (sink_ == nullptr)
                    {
                        *phrSession = E_FAIL;
                        return E_UNEXPECTED;
                    }
                    if (lock_flags_ != 0)
                    {
                        // 재진입이다.
                        // 동기 요청은 거절하고,
                        // 비동기 요청은 지금 진행 중인 session이 끝난 뒤로 미룬다.
                        if ((dwLockFlags & TS_LF_SYNC) != 0)
                        {
                            *phrSession = TS_E_SYNCHRONOUS;
                            return S_OK;
                        }
                        pending_lock_flags_ = dwLockFlags & TS_LF_READWRITE;
                        *phrSession = TS_S_ASYNC;
                        return S_OK;
                    }

                    lock_flags_ = dwLockFlags & TS_LF_READWRITE;
                    insertion_asked_ = false;
                    *phrSession = sink_->OnLockGranted(lock_flags_);
                    lock_flags_ = 0;

                    // session 안에서 들어온 요청을 이어서 처리한다.
                    // 한 번만 이어 준다.
                    //  - 무한히 이어지면 UI thread가 잡힌다.
                    if (pending_lock_flags_ != 0)
                    {
                        const DWORD pending { pending_lock_flags_ };
                        pending_lock_flags_ = 0;
                        lock_flags_ = pending;
                        insertion_asked_ = false;
                        static_cast<void>(sink_->OnLockGranted(pending));
                        lock_flags_ = 0;
                    }

                    publish();
                    return S_OK;
                });
            }

            HRESULT STDMETHODCALLTYPE GetStatus(TS_STATUS* pdcs) override
            {
                if (pdcs == nullptr)
                    return E_INVALIDARG;
                pdcs->dwDynamicFlags = document_.read_only ? TS_SD_READONLY : 0;
                // 한 줄 평문이다.
                // 숨은 글도 여러 선택도 없다.
                pdcs->dwStaticFlags = TS_SS_NOHIDDENTEXT;
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE QueryInsert(const LONG acpTestStart, const LONG acpTestEnd, ULONG, LONG* pacpResultStart, LONG* pacpResultEnd) override
            {
                if (pacpResultStart == nullptr || pacpResultEnd == nullptr)
                    return E_INVALIDARG;
                const LONG end { acp_length(document_.text) };
                if (acpTestStart < 0 || acpTestEnd > end || acpTestStart > acpTestEnd)
                    return E_INVALIDARG;
                *pacpResultStart = acpTestStart;
                *pacpResultEnd = acpTestEnd;
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE GetSelection(const ULONG ulIndex, const ULONG ulCount, TS_SELECTION_ACP* pSelection, ULONG* pcFetched) override
            {
                if (pcFetched == nullptr)
                    return E_INVALIDARG;
                *pcFetched = 0;
                if (read_locked() == false)
                    return TS_E_NOLOCK;
                if (ulCount == 0 || pSelection == nullptr)
                    return S_OK;
                if (ulIndex != 0 && ulIndex != TS_DEFAULT_SELECTION)
                    return E_INVALIDARG;

                const LONG anchor { acp_from_utf8(document_.text, document_.anchor) };
                const LONG caret { acp_from_utf8(document_.text, document_.caret) };
                pSelection[0].acpStart = std::min(anchor, caret);
                pSelection[0].acpEnd = std::max(anchor, caret);
                pSelection[0].style.ase = caret >= anchor ? TS_AE_END : TS_AE_START;
                pSelection[0].style.fInterimChar = FALSE;
                *pcFetched = 1;
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE SetSelection(const ULONG ulCount, const TS_SELECTION_ACP* pSelection) override
            {
                if (write_locked() == false)
                    return TS_E_NOLOCK;
                if (ulCount == 0 || pSelection == nullptr)
                    return S_OK;

                const std::size_t start { utf8_from_acp(document_.text, pSelection[0].acpStart) };
                const std::size_t end { utf8_from_acp(document_.text, pSelection[0].acpEnd) };
                const bool backward { pSelection[0].style.ase == TS_AE_START };
                const std::size_t anchor { backward ? end : start };
                const std::size_t caret { backward ? start : end };
                if (document_.anchor == anchor && document_.caret == caret)
                    return S_OK;
                document_.anchor = anchor;
                document_.caret = caret;
                dirty_ = true;
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE GetText(const LONG acpStart, const LONG acpEnd, WCHAR* pchPlain, const ULONG cchPlainReq, ULONG* pcchPlainRet, TS_RUNINFO* prgRunInfo,
                const ULONG cRunInfoReq, ULONG* pcRunInfoRet, LONG* pacpNext) override
            {
                return guarded([&]() -> HRESULT {
                    if (pcchPlainRet == nullptr || pcRunInfoRet == nullptr || pacpNext == nullptr)
                        return E_INVALIDARG;
                    *pcchPlainRet = 0;
                    *pcRunInfoRet = 0;
                    *pacpNext = acpStart;
                    if (read_locked() == false)
                        return TS_E_NOLOCK;

                    const std::wstring wide { to_utf16(document_.text) };
                    const LONG length { static_cast<LONG>(wide.size()) };
                    if (acpStart < 0 || acpStart > length)
                        return TS_E_INVALIDPOS;
                    const LONG end { acpEnd < 0 || acpEnd > length ? length : acpEnd };
                    if (end < acpStart)
                        return TS_E_INVALIDPOS;

                    ULONG available { static_cast<ULONG>(end - acpStart) };
                    if (pchPlain != nullptr && cchPlainReq > 0)
                    {
                        if (available > cchPlainReq)
                            available = cchPlainReq;
                        std::copy_n(wide.begin() + acpStart, available, pchPlain);
                        *pcchPlainRet = available;
                    }
                    else
                        available = 0;

                    if (prgRunInfo != nullptr && cRunInfoReq > 0)
                    {
                        // 숨은 글이 없으므로 run은 언제나 하나다.
                        prgRunInfo[0].uCount = available;
                        prgRunInfo[0].type = TS_RT_PLAIN;
                        *pcRunInfoRet = 1;
                    }
                    *pacpNext = acpStart + static_cast<LONG>(available);
                    return S_OK;
                });
            }

            HRESULT STDMETHODCALLTYPE SetText(DWORD, const LONG acpStart, const LONG acpEnd, const WCHAR* pchText, const ULONG cch, TS_TEXTCHANGE* pChange) override
            {
                return guarded([&]() -> HRESULT {
                    if (document_.read_only)
                        return TS_E_READONLY;
                    if (write_locked() == false)
                        return TS_E_NOLOCK;
                    if (pChange == nullptr)
                        return E_INVALIDARG;

                    const LONG length { acp_length(document_.text) };
                    if (acpStart < 0 || acpStart > length || acpEnd > length || acpEnd < acpStart)
                        return TS_E_INVALIDPOS;

                    const std::size_t begin { utf8_from_acp(document_.text, acpStart) };
                    const std::size_t finish { utf8_from_acp(document_.text, acpEnd) };
                    std::u8string inserted {};
                    if (const HRESULT read { read_inserted_text(pchText, cch, inserted) }; FAILED(read))
                        return read;

                    // 받은 끝이 surrogate 쌍 가운데면 글자 시작으로 당겨진다. TIP에는 실제로 바꾼 구간을 알린다.
                    const LONG changed_start { acp_from_utf8(document_.text, begin) };
                    const LONG changed_end { acp_from_utf8(document_.text, finish) };

                    replace_text(begin, finish, inserted);

                    pChange->acpStart = changed_start;
                    pChange->acpOldEnd = changed_end;
                    pChange->acpNewEnd = changed_start + acp_length(inserted);
                    return S_OK;
                });
            }

            HRESULT STDMETHODCALLTYPE InsertTextAtSelection(const DWORD dwFlags, const WCHAR* pchText, const ULONG cch, LONG* pacpStart, LONG* pacpEnd, TS_TEXTCHANGE* pChange) override
            {
                return guarded([&]() -> HRESULT {
                    if (document_.read_only && (dwFlags & TS_IAS_QUERYONLY) == 0)
                        return TS_E_READONLY;
                    const LONG selection_begin { acp_from_utf8(document_.text, std::min(document_.caret, document_.anchor)) };
                    const LONG selection_end { acp_from_utf8(document_.text, std::max(document_.caret, document_.anchor)) };

                    if ((dwFlags & TS_IAS_QUERYONLY) != 0)
                    {
                        if (read_locked() == false)
                            return TS_E_NOLOCK;
                        if (pacpStart != nullptr)
                            *pacpStart = selection_begin;
                        if (pacpEnd != nullptr)
                            *pacpEnd = selection_end;
                        insertion_asked_ = true;
                        return S_OK;
                    }

                    if (write_locked() == false)
                        return TS_E_NOLOCK;

                    const std::size_t begin { std::min(document_.caret, document_.anchor) };
                    const std::size_t finish { std::max(document_.caret, document_.anchor) };
                    std::u8string inserted {};
                    if (const HRESULT read { read_inserted_text(pchText, cch, inserted) }; FAILED(read))
                        return read;

                    replace_text(begin, finish, inserted);

                    const LONG new_end { selection_begin + static_cast<LONG>(cch) };
                    if (pacpStart != nullptr)
                        *pacpStart = selection_begin;
                    if (pacpEnd != nullptr)
                        *pacpEnd = new_end;
                    if (pChange != nullptr)
                    {
                        pChange->acpStart = selection_begin;
                        pChange->acpOldEnd = selection_end;
                        pChange->acpNewEnd = new_end;
                    }
                    return S_OK;
                });
            }

            HRESULT STDMETHODCALLTYPE GetEndACP(LONG* pacp) override
            {
                if (pacp == nullptr)
                    return E_INVALIDARG;
                if (read_locked() == false)
                    return TS_E_NOLOCK;
                *pacp = acp_length(document_.text);
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE GetActiveView(TsViewCookie* pvcView) override
            {
                if (pvcView == nullptr)
                    return E_INVALIDARG;
                // 한 줄 박스 하나라 view도 하나다.
                *pvcView = 0;
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE GetACPFromPoint(TsViewCookie, const POINT*, DWORD, LONG*) override
            {
                // 포인터로 조합 글 안을 찍는 기능은 두지 않는다.
                // 한 줄 박스에서는 얻는 것보다 어긋날 위험이 크다.
                return E_NOTIMPL;
            }

            HRESULT STDMETHODCALLTYPE GetTextExt(TsViewCookie, const LONG acpStart, const LONG acpEnd, RECT* prc, BOOL* pfClipped) override
            {
                return guarded([&]() -> HRESULT {
                    if (prc == nullptr || pfClipped == nullptr)
                        return E_INVALIDARG;
                    *pfClipped = FALSE;
                    if (read_locked() == false)
                        return TS_E_NOLOCK;
                    if (host_ == nullptr)
                        return E_FAIL;

                    std::size_t begin { utf8_from_acp(document_.text, acpStart) };
                    std::size_t end { utf8_from_acp(document_.text, acpEnd) };
                    // 화면의 조합 글은 앱의 글 위에 있다. 후보 창도 그 자리에 붙인다.
                    const std::optional<composition_overlay::placement> placed { placement() };
                    //  - 조합 밖의 글도 앱의 화면에 있는 자리로 답한다. 입력기의 문서에만 있는 글은 보이지 않으므로 조합의 끝이다.
                    if (placed.has_value())
                        std::tie(begin, end) = overlay_.locate(*placed, document_, begin, end);
                    const std::optional<RECT> rect { host_->text_screen_rect(placed.has_value() ? placed->document : document_, begin, end) };
                    if (rect.has_value() == false)
                        // 아직 배치를 모른다.
                        // TSF는 이 값을 보고 다시 묻는다.
                        return TS_E_NOLAYOUT;
                    *prc = *rect;
                    return S_OK;
                });
            }

            HRESULT STDMETHODCALLTYPE GetScreenExt(TsViewCookie, RECT* prc) override
            {
                return guarded([&]() -> HRESULT {
                    if (prc == nullptr)
                        return E_INVALIDARG;
                    if (host_ == nullptr)
                        return E_FAIL;
                    const std::optional<composition_overlay::placement> placed { placement() };
                    const shadow_document& shown { placed.has_value() ? placed->document : document_ };
                    const std::optional<RECT> rect { host_->text_screen_rect(shown, 0, shown.text.size()) };
                    if (rect.has_value() == false)
                        return TS_E_NOLAYOUT;
                    *prc = *rect;
                    return S_OK;
                });
            }

            // 서식·임베드는 한 줄 평문 박스에 뜻이 없다.
            HRESULT STDMETHODCALLTYPE GetFormattedText(LONG, LONG, IDataObject**) override
            {
                return E_NOTIMPL;
            }

            HRESULT STDMETHODCALLTYPE GetEmbedded(LONG, REFGUID, REFIID, IUnknown**) override
            {
                return E_NOTIMPL;
            }

            HRESULT STDMETHODCALLTYPE QueryInsertEmbedded(const GUID*, const FORMATETC*, BOOL* pfInsertable) override
            {
                if (pfInsertable == nullptr)
                    return E_INVALIDARG;
                *pfInsertable = FALSE;
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE InsertEmbedded(DWORD, LONG, LONG, IDataObject*, TS_TEXTCHANGE*) override
            {
                return E_NOTIMPL;
            }

            HRESULT STDMETHODCALLTYPE InsertEmbeddedAtSelection(DWORD, IDataObject*, LONG*, LONG*, TS_TEXTCHANGE*) override
            {
                return E_NOTIMPL;
            }

            // 속성은 지원하지 않는다.
            // 요청은 받아 두고 조회에 0개를 돌려준다.
            //  - 실패를 돌려주면 일부 TIP이 조합을 시작하지 못한다.
            HRESULT STDMETHODCALLTYPE RequestSupportedAttrs(DWORD, ULONG, const TS_ATTRID*) override
            {
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE RequestAttrsAtPosition(LONG, ULONG, const TS_ATTRID*, DWORD) override
            {
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE RequestAttrsTransitioningAtPosition(LONG, ULONG, const TS_ATTRID*, DWORD) override
            {
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE FindNextAttrTransition(LONG, LONG, ULONG, const TS_ATTRID*, DWORD, LONG* pacpNext, BOOL* pfFound, LONG* plFoundOffset) override
            {
                if (pacpNext == nullptr || pfFound == nullptr || plFoundOffset == nullptr)
                    return E_INVALIDARG;
                *pacpNext = 0;
                *pfFound = FALSE;
                *plFoundOffset = 0;
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE RetrieveRequestedAttrs(ULONG, TS_ATTRVAL*, ULONG* pcFetched) override
            {
                if (pcFetched == nullptr)
                    return E_INVALIDARG;
                *pcFetched = 0;
                return S_OK;
            }

            // --- ITfContextOwnerCompositionSink ---

            HRESULT STDMETHODCALLTYPE OnStartComposition(ITfCompositionView* pComposition, BOOL* pfOk) override
            {
                if (pfOk != nullptr)
                    *pfOk = document_.read_only ? FALSE : TRUE;
                if (document_.read_only)
                    return S_OK;
                composing_ = true;
                composing_begin_ = 0;
                composing_end_ = 0;
                update_composing_range(pComposition);
                // 있던 글을 덮고 시작한 조합이다. 새 글을 고른 글 위에 치는 조합도 그 글을 덮고 시작하지만, 그 앞에 넣을 자리를
                // 묻거나(`InsertTextAtSelection`) 글부터 쓴다. 재변환은 구간을 스스로 고른다.
                converting_ = composing_begin_ != composing_end_ && insertion_asked_ == false && replacement_.has_value() == false;
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE OnUpdateComposition(ITfCompositionView* pComposition, ITfRange*) override
            {
                if (document_.read_only)
                    return S_OK;
                // focus를 잃었다가 돌아오는 동안 TIP이 기존 composition을
                // 갱신하는 구현도 있다. OnStart만 믿으면 이때 OS 조합 UI만
                // 남고 custom 조합 표시는 다시 켜지지 않는다.
                composing_ = true;
                update_composing_range(pComposition);
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE OnEndComposition(ITfCompositionView*) override
            {
                return guarded([&]() -> HRESULT {
                    const bool was_composing { composing_ };
                    // 확정된 글은 그림자에 이미 들어와 있다.
                    // 이제 초안으로 보낸다.
                    composing_ = false;
                    composing_begin_ = 0;
                    composing_end_ = 0;
                    // fallback으로 이미 끝낸 composition의 늦은 callback이면
                    // 같은 replace_all과 표시 해제를 두 번 보내지 않는다.
                    if (was_composing == false)
                        return S_OK;
                    dirty_ = true;
                    publish();
                    clear_composition_view();
                    return S_OK;
                });
            }

        private:
            // 앱에 보냈고 아직 돌아오지 않은 입력 하나다.
            struct pending_input
            {
                // 편집의 번호다. 창의 글자 경로로 간 글자는 0이다.
                std::uint64_t sequence { 0 };
                // 이 입력까지 처리된 글이다.
                std::shared_ptr<const std::u8string> text {};
                std::chrono::steady_clock::time_point sent {};
                // 이 편집이 글에 하는 일과, 그것을 실은 메시지의 표다.
                composition_overlay::change sent_change {};
                // 이 입력까지 글자 경로로 넣은 글자의 수다 (`typed_character::order`).
                std::uint64_t typed { 0 };
            };

            ~text_store()
            {
                if (sink_ != nullptr)
                    sink_->Release();
                if (sink_identity_ != nullptr)
                    sink_identity_->Release();
            }

            // 결과를 모르는 입력을 보냈다. 문서를 앱의 글과 갈라 둔다. 글을 받지 않는 칸이면 거짓이다.
            [[nodiscard]] bool begin_overlay()
            {
                if (host_ == nullptr || target_.has_value() == false || document_.read_only)
                    return false;
                if (overlay_.active())
                    return true;
                std::vector<composition_overlay::change> sent {};
                for (pending_input& waiting : pending_)
                {
                    if (waiting.sequence != 0)
                        sent.push_back(std::move(waiting.sent_change));
                }
                pending_.clear();
                typed_.clear();
                overlay_.begin(host_->committed_document(), rest_, std::move(sent));
                return true;
            }

            // 재변환은 선택과 다른 곳도 바꾼다. 조합 도중 같은 구간을 여러 번 고쳐도 앱에는 조합 전 글에서 바꾼 범위를 알린다.
            void replace_text(const std::size_t begin, const std::size_t finish, const std::u8string_view inserted)
            {
                document_.text.replace(begin, finish - begin, inserted);
                text::extend_replacement(replacement_, { begin, finish - begin, inserted.size() });
                document_.caret = begin + inserted.size();
                document_.anchor = document_.caret;
                dirty_ = true;
            }

            void clear_changes() noexcept
            {
                dirty_ = false;
                replacement_.reset();
                converting_ = false;
            }

            // TIP이 caret이나 고른 글 자리에 새 글을 썼는가다. 아무것도 쓰지 않았거나 있던 글을 재변환하는 중이면 거짓이다.
            [[nodiscard]] bool typed_new_text() const noexcept
            {
                return replacement_.has_value() && converting_ == false;
            }

            // 갈려 있는 동안 조합이 화면에서 설 자리다.
            [[nodiscard]] std::optional<composition_overlay::placement> placement() const
            {
                return composing_ && overlay_.active() ? overlay_.place(document_, typed_new_text()) : std::nullopt;
            }

            [[nodiscard]] bool read_locked() const noexcept
            {
                return (lock_flags_ & TS_LF_READ) == TS_LF_READ;
            }

            [[nodiscard]] bool write_locked() const noexcept
            {
                return (lock_flags_ & TS_LF_READWRITE) == TS_LF_READWRITE;
            }

            // 답을 더 기다리지 않는다.
            void release_pending()
            {
                for (const pending_input& input : pending_)
                    released_.add(input.sequence);
                pending_.clear();
            }

            // 앞의 입력들에 답이 왔다. 그때의 글을 새 기준으로 삼아 남은 입력을 기다린다.
            void take_answer(const std::vector<pending_input>::iterator rest, const shadow_document& committed, const std::chrono::steady_clock::time_point now)
            {
                // 거기까지 보낸 글이 그대로 왔으면 먼저 넣은 글자도 앱이 받았다. 그 뒤에 빠지면 앱이 바꾼 것이다.
                if (const pending_input& last { *std::prev(rest) }; committed.text == *last.text)
                    std::erase_if(typed_, [&last](const typed_character& character) { return character.order <= last.typed; });
                pending_.erase(pending_.begin(), rest);
                seen_text_ = std::make_shared<const std::u8string>(committed.text);
                handled_since_.reset();
                pending_deadline_ = now + (awaiting_only_characters() ? character_wait() : tsf_input_session::acknowledge_wait);
            }

            // 답이 없는 글자를 기다리는 한도다. 앱이 버린 글자(빈칸을 받지 않는 칸)를 오래 기다리면 다음 음절이 없는 글자
            // 위에 선다. 앱이 편집에 답하는 데 걸린 시간의 두 배면 처리한 글자는 돌아온다.
            [[nodiscard]] std::chrono::steady_clock::duration character_wait() const noexcept
            {
                constexpr std::chrono::steady_clock::duration shortest { std::chrono::milliseconds { 50 } };
                return std::clamp<std::chrono::steady_clock::duration>(answer_time_ * 2, shortest, tsf_input_session::acknowledge_wait);
            }

            // 조합 구간을 ACP로 다시 읽는다.
            // 못 읽으면 직전 값을 그대로 둔다.
            void update_composing_range(ITfCompositionView* const view)
            {
                if (view == nullptr)
                    return;
                ITfRange* range { nullptr };
                if (FAILED(view->GetRange(&range)) || range == nullptr)
                    return;

                ITfRangeACP* range_acp { nullptr };
                if (SUCCEEDED(range->QueryInterface(IID_ITfRangeACP, reinterpret_cast<void**>(&range_acp))) && range_acp != nullptr)
                {
                    LONG start { 0 };
                    LONG count { 0 };
                    if (SUCCEEDED(range_acp->GetExtent(&start, &count)))
                    {
                        composing_begin_ = start;
                        composing_end_ = start + count;
                    }
                    range_acp->Release();
                }
                range->Release();
            }

            std::atomic<long> references_ { 1 };
            tsf_host* host_ { nullptr };
            ITextStoreACPSink* sink_ { nullptr };
            // sink의 COM identity다. 재등록·해제의 동일성 비교에 쓴다.
            IUnknown* sink_identity_ { nullptr };
            DWORD sink_mask_ { 0 };
            DWORD lock_flags_ { 0 };
            DWORD pending_lock_flags_ { 0 };

            std::optional<text_input_target> target_ {};
            shadow_document document_ {};
            // 그림자가 딛고 선 확정 글이다 (마지막으로 실은 앱의 글이거나 마지막으로 보낸 글). 다음 편집의 바탕이 된다.
            std::shared_ptr<const std::u8string> base_ {};
            // 앱의 처리를 기다리는 입력들이다. 보낸 차례로 든다.
            std::vector<pending_input> pending_ {};
            released_edits released_ {};
            // 조합을 뺀 문서다. 조합 중에는 조합이 시작될 때의 것이다.
            shadow_document rest_ {};
            // 결과를 모르는 입력이 앱에 있는 동안 조합과 확정을 앱의 글 위에 짓는다. 그동안 `pending_`은 비어 있다.
            composition_overlay overlay_ {};
            // 앱이 보낸 편집을 모두 처리한 것을 처음 본 때다. 번호를 옮기지 않은 편집을 기다리는 한도의 기준이다.
            std::optional<std::chrono::steady_clock::time_point> handled_since_ {};
            // 글자 경로로 먼저 넣었고 앱의 글에 든 것을 아직 보지 못한 글자들과, 지금까지 넣은 글자의 수다.
            std::vector<typed_character> typed_ {};
            std::uint64_t typed_count_ { 0 };
            std::chrono::steady_clock::time_point pending_deadline_ {};
            // 지금 기다림이 시간으로 끝나는 때다. 앱이 답할 때까지 두는 기다림이면 비어 있다.
            std::optional<std::chrono::steady_clock::time_point> wait_end_ {};
            // 앱이 마지막 편집에 답하는 데 걸린 시간이다.
            std::chrono::steady_clock::duration answer_time_ { tsf_input_session::acknowledge_wait };
            // 마지막으로 본 앱의 번호와 글이다. 글은 입력을 기다리는 동안에만 뜻이 있다.
            std::uint64_t seen_sequence_ { 0 };
            std::shared_ptr<const std::u8string> seen_text_ {};
            // 앱이 편집의 번호를 돌려준 적이 있다.
            bool acknowledges_ { false };
            // 조합을 확정하지 않고 끝내는 중이다.
            bool discarding_ { false };
            // 그림자가 마지막 게시 이후 바뀌었다.
            bool dirty_ { false };
            // 마지막 확정 이후 TIP이 글을 쓴 구간이다. 선택만 옮겼으면 비어 있다.
            std::optional<text::text_change> replacement_ {};
            // 이 lock에서 TIP이 새 글을 넣을 자리를 물었다.
            bool insertion_asked_ { false };
            // 지금 조합은 있던 글을 바꾸는 재변환이다.
            bool converting_ { false };
            bool composing_ { false };
            LONG composing_begin_ { 0 };
            LONG composing_end_ { 0 };
        };
    }

    ITextStoreACP2* create_text_store_for_test(tsf_host& host)
    {
        return new text_store { host };
    }

    void reset_text_store_document_for_test(ITextStoreACP2& store, const std::optional<text_input_target> target, shadow_document document)
    {
        // `create_text_store_for_test`가 만든 store만 오므로 실제 타입이 확실하다.
        static_cast<text_store&>(store).reset_document(target, std::move(document));
    }

    class tsf_input_session::implementation
    {
    public:
        implementation(HWND window, tsf_host& host) noexcept
            : host_ { &host }
            , window_ { window } // HWND가 없는 session은 COM 수명 test용이라 focus가 있다고 본다.
            , window_focused_ { window == nullptr || GetFocus() == window }
        {
        }

        implementation(const implementation&) = delete;
        implementation(implementation&&) = delete;
        implementation& operator=(const implementation&) = delete;
        implementation& operator=(implementation&&) = delete;

        ~implementation()
        {
            disarm_wait();
            set_ime_detached(false);
            // 조합 글을 확정해 보낸다. 소멸자에서 나간 예외는 프로세스를 끝내므로 남은 예외를 여기서 거두고 TSF를 마저 놓는다.
            //  - 이 session에는 진단을 남길 길이 없다. 앱의 함수가 던진 것은 host가 이미 거두고 알렸다.
            try
            {
                finish_composition();
            }
            catch (...)
            {
                // 확정 글을 담지 못했다. 그 글만 잃는다.
            }
            if (thread_manager_ != nullptr)
            {
                release_thread_focus();
                if (document_manager_ != nullptr)
                    static_cast<void>(document_manager_->Pop(TF_POPF_ALL));
                static_cast<void>(thread_manager_->Deactivate());
            }
            if (keystroke_manager_ != nullptr)
                keystroke_manager_->Release();
            if (context_ != nullptr)
                context_->Release();
            if (document_manager_ != nullptr)
                document_manager_->Release();
            if (inactive_document_manager_ != nullptr)
                inactive_document_manager_->Release();
            if (thread_manager_ != nullptr)
                thread_manager_->Release();
            if (store_ != nullptr)
                store_->Release();
        }

        [[nodiscard]] bool initialize()
        {
            if (FAILED(CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_ITfThreadMgr2, reinterpret_cast<void**>(&thread_manager_))) || thread_manager_ == nullptr)
                return false;
            if (FAILED(thread_manager_->ActivateEx(&client_id_, TF_TMAE_NOACTIVATETIP)))
                return false;
            if (FAILED(thread_manager_->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&keystroke_manager_))))
                keystroke_manager_ = nullptr;
            // SetFocus(nullptr)는 API 계약상 유효한 focus 대상이 아니고 실제로
            // 직전 document manager를 그대로 두는 Windows 구현도 있다.
            // text target이 없을 때 초점을 받을 빈 document를 따로 둔다.
            if (FAILED(thread_manager_->CreateDocumentMgr(&inactive_document_manager_)) || inactive_document_manager_ == nullptr)
                return false;
            if (FAILED(thread_manager_->CreateDocumentMgr(&document_manager_)) || document_manager_ == nullptr)
                return false;

            store_ = new text_store { *host_ };
            TfEditCookie cookie { 0 };
            if (FAILED(document_manager_->CreateContext(client_id_, 0, static_cast<ITextStoreACP2*>(store_), &context_, &cookie)) || context_ == nullptr)
                return false;
            if (FAILED(document_manager_->Push(context_)))
                return false;
            return true;
        }

        void synchronize(const std::chrono::steady_clock::time_point now)
        {
            if (store_ == nullptr || thread_manager_ == nullptr)
                return;

            // element의 논리 focus와 HWND의 keyboard focus가 모두 있어야
            // 이 문서가 TIP의 입력 대상이다. HWND focus 상실은 target을 즉시
            // 비우고, 논리 focus도 별도 raw input으로 뒤이어 해제된다.
            // 암호 칸은 TIP에 넘기지 않는다 — 초점이 없을 때처럼 빈 document가 초점을 받고, 창의 IME 문맥도
            // 떼어 낸다. 키는 한글 모드여도 영문 그대로 WM_CHAR로 칸에 간다 (Windows 표준 암호 칸과 같다).
            std::optional<text_input_target> target {};
            shadow_document committed {};
            // 암호 여부만 물어도 글 전체가 복사된다. 이 동기화 안에서 같은 문서로 칸 종류와 글을 함께 본다.
            const auto read_document = [&] {
                target = window_focused_ ? host_->focused_text_target() : std::nullopt;
                committed = target.has_value() ? host_->committed_document() : shadow_document {};
            };
            const auto read_focus = [&] {
                read_document();
                // 글을 답하던 보통 칸이 한 번 던졌다고 조합을 끝내지 않는다. 초점부터 한 번만 다시 묻는다.
                // 두 번 모두 던지면 읽기 전용으로 두고, 암호 칸이거나 처음 보는 칸이면 곧바로 입력기를 뗀다.
                if (committed.read_failed && committed.secret == false)
                    read_document();
                const bool secret { committed.secret };
                if (secret)
                {
                    target.reset();
                    committed = {};
                }
                set_ime_detached(secret);
            };

            // IMM 문맥이나 TSF 초점을 바꾸면 그 안에서 앱이 칸을 바꿀 수 있다. 돌아오면 대상과 암호 여부부터 다시 본다.
            const bool detached { ime_detached_ };
            read_focus();
            if (detached != ime_detached_)
                read_focus();
            if (target.has_value() && target == store_->target() && acquire_thread_focus())
                read_focus();

            if (target != store_->target())
            {
                // 옛 칸의 조합을 확정하면 앱이 새 칸의 글이나 초점을 바꿀 수 있다.
                if (store_->composing())
                {
                    finish_composition();
                    read_focus();
                }
                store_->reset_document(target, std::move(committed));
                if (target.has_value())
                    static_cast<void>(acquire_thread_focus());
                else
                    release_thread_focus();
                return;
            }
            if (target.has_value() == false)
                return;

            if (committed.read_only && store_->composing())
            {
                // 먼저 쓰기를 막은 뒤 OS 조합을 끝내므로 조합 글이 새 초안으로 확정되지 않는다.
                store_->reset_document(target, std::move(committed));
                finish_composition();
                return;
            }
            // 답을 기다리다 문서를 갈라 두기로 할 수도 있다.
            const bool waiting { store_->overlaid() || store_->awaiting_input(committed, now) };
            if (store_->overlaid())
            {
                // 쓰기가 막힌 칸에는 보낸 것도 들어가지 않는다. 기다리지 않는다.
                if (committed.read_only)
                {
                    store_->reset_document(target, std::move(committed));
                    return;
                }
                if (store_->follow(committed, now))
                {
                    store_->begin_discard();
                    terminate_composition();
                    store_->end_discard();
                    store_->load_ground();
                }
                return;
            }
            if (waiting)
                return;
            if (store_->composing())
            {
                if (store_->stands_on(committed) || store_->stands_on_dropped(committed))
                    return;
                // 앱의 글이 이긴다. 조합 글을 확정하면 앱이 바꾼 글을 덮으므로 버린다.
                //  - 조합을 끝낸 **뒤에** 글을 바꾼다. 조합 도중 글이 밑에서 바뀌면 TIP이 혼란에 빠진다.
                store_->begin_discard();
                terminate_composition();
                store_->end_discard();
                read_focus();
                store_->reset_document(target, std::move(committed));
                if (target.has_value() == false)
                    release_thread_focus();
                return;
            }

            if (committed == store_->document())
                return;
            store_->reset_document(target, std::move(committed));
        }

        void set_window_focused(const bool focused)
        {
            window_focused_ = focused;
            synchronize(std::chrono::steady_clock::now());
        }

        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> wait_deadline() const
        {
            return store_ != nullptr ? store_->wait_deadline() : std::nullopt;
        }

        // 기다림의 끝에 맞춰 타이머를 걸거나 푼다. 끝이 그대로면 두어, 키를 이어 쳐도 다시 걸지 않는다.
        void arm_wait()
        {
            const std::optional<std::chrono::steady_clock::time_point> deadline { wait_deadline() };
            if (window_ == nullptr || deadline == armed_wait_)
                return;
            disarm_wait();
            if (deadline.has_value() == false)
                return;
            const auto remaining { std::chrono::ceil<std::chrono::milliseconds>(*deadline - std::chrono::steady_clock::now()).count() };
            if (SetTimer(window_, tsf_input_session::wait_timer_id, static_cast<UINT>(std::max<long long>(remaining, USER_TIMER_MINIMUM)), nullptr) != 0)
                armed_wait_ = deadline;
        }

        void disarm_wait() noexcept
        {
            if (armed_wait_.has_value())
                KillTimer(window_, tsf_input_session::wait_timer_id);
            armed_wait_.reset();
        }

        [[nodiscard]] bool handle_key(const UINT message, const WPARAM word_parameter, const LPARAM long_parameter)
        {
            if (keystroke_manager_ == nullptr || store_ == nullptr || store_->target().has_value() == false)
                return false;

            BOOL eaten { FALSE };
            const bool down { message == WM_KEYDOWN };
            // 앱이 버린 글자를 기다리던 중이면 TIP이 다음 조합을 시작하기 전에 앱의 글로 돌아간다.
            //  - 앞 키의 답이 이미 왔으면 그 글도 싣는다.
            if (down && store_->composing() == false && (store_->awaiting_only_characters() || store_->overlaid()))
                synchronize(std::chrono::steady_clock::now());
            const HRESULT tested {
                down ? keystroke_manager_->TestKeyDown(word_parameter, long_parameter, &eaten) : keystroke_manager_->TestKeyUp(word_parameter, long_parameter, &eaten),
            };
            if (FAILED(tested) || eaten == FALSE)
                return false;

            eaten = FALSE;
            const HRESULT handled {
                down ? keystroke_manager_->KeyDown(word_parameter, long_parameter, &eaten) : keystroke_manager_->KeyUp(word_parameter, long_parameter, &eaten),
            };
            return SUCCEEDED(handled) && eaten != FALSE;
        }

        [[nodiscard]] bool composing() const noexcept
        {
            return store_ != nullptr && store_->composing();
        }

        void note_typed_character(const char32_t character, const std::uint64_t ticket)
        {
            if (store_ != nullptr)
                store_->type(character, ticket);
        }

        void note_key(const std::uint64_t ticket)
        {
            if (store_ != nullptr)
                store_->note_input(ticket);
        }

        void note_input_report(const std::uint64_t ticket)
        {
            if (store_ == nullptr || store_->overlaid() == false)
                return;
            store_->note_input_report(ticket);
            // 답이 실린 tree를 이미 그렸을 수 있다. 다음 frame을 기다리지 않는다.
            synchronize(std::chrono::steady_clock::now());
        }

        void note_posted_edit()
        {
            if (store_ != nullptr)
                store_->note_posted_edit();
        }

        void commit_composition()
        {
            finish_composition();
        }

        void start_composition_for_test()
        {
            BOOL accepted { FALSE };
            if (store_ != nullptr)
                static_cast<void>(store_->OnStartComposition(nullptr, &accepted));
        }

        [[nodiscard]] bool owns_tsf_focus() const noexcept
        {
            if (thread_manager_ == nullptr || document_manager_ == nullptr)
                return false;
            ITfDocumentMgr* focused { nullptr };
            const bool owns { SUCCEEDED(thread_manager_->GetFocus(&focused)) && focused == document_manager_ };
            if (focused != nullptr)
                focused->Release();
            return owns;
        }

    private:
        // local flag만 내리면 TIP의 composition object가 context에 남는다.
        // 다음 focus에서 OnStart 없이 OnUpdate만 오는 TIP이 있어 custom 조합
        // 표시가 복구되지 않으므로 context owner API로 실제 조합을 끝낸다.
        void terminate_composition()
        {
            ITfContextOwnerCompositionServices* services { nullptr };
            if (context_ != nullptr
                && SUCCEEDED(context_->QueryInterface(IID_ITfContextOwnerCompositionServices, reinterpret_cast<void**>(&services)))
                && services != nullptr)
            {
                static_cast<void>(services->TerminateComposition(nullptr));
                services->Release();
            }
        }

        // 조합 글을 확정하고 끝낸다.
        void finish_composition()
        {
            if (store_ == nullptr || store_->composing() == false)
                return;
            terminate_composition();

            // context가 이미 stack에서 빠졌거나 TIP이 lock을 쥔 경우의
            // 마지막 안전망이다. 늦은 OnEnd는 text_store가 중복 게시를 막는다.
            if (store_->composing())
                store_->finish_composition();
        }

        // 창의 IME 문맥을 떼거나 되돌린다. 빈 document만 초점에 두면 TSF의 TIP은 조합하지 않지만, 한글 모드의
        // IME가 IMM 호환 층으로 자기 조합 창을 띄운다. WPF의 PasswordBox처럼 IMM 문맥까지 떼어야 IME가 뜨지
        // 않는다. 되돌릴 때는 창의 기본 문맥이라 사용자가 두었던 한/영 상태가 그대로 돌아온다.
        void set_ime_detached(const bool detached) noexcept
        {
            if (window_ == nullptr || detached == ime_detached_)
                return;
            ime_detached_ = detached;
            static_cast<void>(ImmAssociateContextEx(window_, nullptr, detached ? 0 : IACE_DEFAULT));
        }

        // 성공 여부와 무관하게 SetFocus를 불렀으면 참이다. 그 안에서 돌아온 뒤에는 앞서 읽은 문서를 쓰지 않는다.
        [[nodiscard]] bool acquire_thread_focus() noexcept
        {
            if (owns_tsf_focus())
                return false;
            static_cast<void>(thread_manager_->SetFocus(document_manager_));
            return true;
        }

        // thread manager는 스레드 단위 공유 객체다 (창마다 session이 하나씩이라 여럿이 쓴다).
        // 초점은 **자기 문서가 잡고 있을 때만** 놓아, 다른 session이 방금
        // 잡은 초점을 이 session의 해제가 늦게 덮지 않는다 (multi-window-design.md).
        void release_thread_focus() noexcept
        {
            if (thread_manager_ == nullptr || document_manager_ == nullptr || inactive_document_manager_ == nullptr)
                return;
            ITfDocumentMgr* focused { nullptr };
            if (SUCCEEDED(thread_manager_->GetFocus(&focused)) && focused == document_manager_)
                static_cast<void>(thread_manager_->SetFocus(inactive_document_manager_));
            if (focused != nullptr)
                focused->Release();
        }

        tsf_host* host_ { nullptr };
        HWND window_ { nullptr };
        bool window_focused_ { false };
        // 암호 칸 때문에 창의 IME 문맥을 떼어 둔 동안 참이다.
        bool ime_detached_ { false };
        // 창에 걸어 둔 타이머가 깨울 때다.
        std::optional<std::chrono::steady_clock::time_point> armed_wait_ {};
        ITfThreadMgr2* thread_manager_ { nullptr };
        ITfKeystrokeMgr* keystroke_manager_ { nullptr };
        ITfDocumentMgr* inactive_document_manager_ { nullptr };
        ITfDocumentMgr* document_manager_ { nullptr };
        ITfContext* context_ { nullptr };
        text_store* store_ { nullptr };
        TfClientId client_id_ { 0 };
    };

    std::unique_ptr<tsf_input_session> tsf_input_session::create(const HWND window, tsf_host& host)
    {
        auto impl { std::make_unique<implementation>(window, host) };
        if (impl->initialize() == false)
            return nullptr;
        return std::unique_ptr<tsf_input_session> { new tsf_input_session { std::move(impl) } };
    }

    tsf_input_session::tsf_input_session(std::unique_ptr<implementation> impl) noexcept
        : impl_ { std::move(impl) }
    {
    }

    tsf_input_session::~tsf_input_session() = default;

    void tsf_input_session::synchronize(const std::chrono::steady_clock::time_point now)
    {
        impl_->synchronize(now);
        impl_->arm_wait();
    }

    std::optional<std::chrono::steady_clock::time_point> tsf_input_session::wait_deadline() const
    {
        return impl_->wait_deadline();
    }

    void tsf_input_session::wait_elapsed()
    {
        impl_->disarm_wait();
        synchronize();
    }

    void tsf_input_session::set_window_focused(const bool focused)
    {
        impl_->set_window_focused(focused);
        impl_->arm_wait();
    }

    bool tsf_input_session::handle_key(const UINT message, const WPARAM word_parameter, const LPARAM long_parameter)
    {
        const bool eaten { impl_->handle_key(message, word_parameter, long_parameter) };
        impl_->arm_wait();
        return eaten;
    }

    void tsf_input_session::note_typed_character(const char32_t character, const std::uint64_t ticket)
    {
        impl_->note_typed_character(character, ticket);
        impl_->arm_wait();
    }

    void tsf_input_session::note_key(const std::uint64_t ticket)
    {
        impl_->note_key(ticket);
        impl_->arm_wait();
    }

    void tsf_input_session::note_input_report(const std::uint64_t ticket)
    {
        impl_->note_input_report(ticket);
        impl_->arm_wait();
    }

    void tsf_input_session::note_posted_edit()
    {
        impl_->note_posted_edit();
        impl_->arm_wait();
    }

    void tsf_input_session::commit_composition()
    {
        impl_->commit_composition();
        impl_->arm_wait();
    }

    bool tsf_input_session::composing() const noexcept
    {
        return impl_->composing();
    }

    bool tsf_input_session::owns_tsf_focus() const noexcept
    {
        return impl_->owns_tsf_focus();
    }

    void start_session_composition_for_test(tsf_input_session& session)
    {
        session.impl_->start_composition_for_test();
    }
}

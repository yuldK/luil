#pragma once

#include "host/composition_overlay.h"
#include "host/text_input_host.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace luil::android {
    // IME가 보는 글의 한 구간이다. 단위는 **UTF-16 코드 단위**다 (Java `Editable`의 index).
    // 정해지지 않은 구간은 둘 다 -1이다.
    struct ime_span
    {
        std::int32_t start { -1 };
        std::int32_t end { -1 };

        [[nodiscard]] bool defined() const noexcept
        {
            return start >= 0 && end >= 0;
        }

        [[nodiscard]] bool operator==(const ime_span&) const noexcept = default;
    };

    // IME 편집 상태다 (GameTextInput의 `GameTextInputState`에서 옮긴 값).
    struct ime_state
    {
        std::u8string text {};
        ime_span selection {};
        ime_span composing {};

        [[nodiscard]] bool operator==(const ime_state&) const = default;
    };

    // GameTextInput의 상태 버퍼다. GameActivity는 `GameTextInput_init`에 크기를 주지 않아 65,536바이트다.
    inline constexpr std::size_t ime_buffer_bytes { 65536 };
    // IME와 주고받는 글의 상한이다 (modified UTF-8 byte, 끝의 NUL은 세지 않는다).
    //  - 버퍼에서 끝의 NUL과 여유를 뺀 값이다. 버퍼에 다 들지 못해 잘린 상태는 길이가 버퍼 끝에 붙어 온다.
    //    여유가 있어야 온전한 글과 그것을 길이만 보고 가를 수 있다.
    inline constexpr std::size_t ime_text_limit { ime_buffer_bytes - 16 };

    // Java가 쓰는 modified UTF-8과 표준 UTF-8을 오간다.
    // BMP 밖 글자는 modified UTF-8에서 surrogate 쌍(3바이트씩)으로, U+0000은 `C0 80`으로 온다.
    [[nodiscard]] std::u8string utf8_from_modified_utf8(std::string_view text);
    [[nodiscard]] std::string modified_utf8_from_utf8(std::u8string_view text);
    // `modified_utf8_from_utf8`이 낼 byte 수다.
    [[nodiscard]] std::size_t modified_utf8_size(std::u8string_view text) noexcept;
    // UTF-16 코드 단위 index와 UTF-8 byte offset을 오간다. 범위 밖은 끝으로 자른다.
    // surrogate 쌍 가운데를 가리키는 index는 글자 시작으로 돌린다.
    [[nodiscard]] std::size_t utf8_offset_from_utf16(std::u8string_view text, std::int32_t index) noexcept;
    [[nodiscard]] std::int32_t utf16_offset_from_utf8(std::u8string_view text, std::size_t offset) noexcept;

    // Android IME(GameTextInput) 하나와 luil 텍스트 칸을 잇는다.
    //
    // TSF의 그림자 문서와 같은 원리다. 초점을 가진 칸의 확정 글을 IME에 넘기고, IME가 고친
    // 상태가 오면 조합 중이면 `post_composition`(화면에만), 조합이 없으면 `post_edit`의
    // `replace_all` 하나로 확정한다. 앱이 글을 바꾸면(하드웨어 키, 붙여넣기) 다음
    // `synchronize`가 IME에 다시 넘긴다. 조합 중에 앱이 글을 바꾸면 조합 글을 버리고 앱의 글을 넘긴다.
    //  - IME 밖에서 글을 바꾸는 사용자의 입력(하드웨어 키, 편집 메뉴의 붙여넣기)은 앱이 바꾼 것으로 보지 않는다. host가
    //    `note_key`나 `note_posted_edit`으로 알리면, 그 답이 올 때까지 IME의 글은 그대로 두고 조합 표시와 확정만 앱의 글
    //    위에 짓는다 (`composition_overlay`).
    //  - 글이 platform의 상한(`platform::text_limit`)을 넘는 칸은 IME에 넘기지 않고 그 칸의 IME 편집을 받지 않는다.
    //    키보드를 내리고 IME의 상태를 비운다. 글이 상한 안으로 돌아오면 다시 넘긴다.
    //  - GameActivity를 모른다. 상태를 넘기고 키보드를 띄우는 일은 `platform`이 한다.
    //  - UI thread에서만 쓴다. GameTextInput의 상태도 그 thread에서 읽는다.
    class ime_session
    {
    public:
        struct platform
        {
            // IME의 편집 상태를 이 값으로 바꾼다.
            std::function<void(const ime_state&)> set_state {};
            // 소프트 키보드를 띄우거나 내린다. `secret`이면 암호 칸의 키보드다 (추천·학습 없음).
            // 키보드의 종류는 띄울 때 정해지므로, 띄운 채로 칸의 종류가 바뀌면 다시 불러 세운다.
            std::function<void(bool show, bool secret)> show_keyboard {};
            // 한 줄 칸에서 IME가 줄을 바꿨다 (Enter). 칸은 줄바꿈을 받지 않고 이 동작으로 바꾼다. 고른 글은 지우지 않는다.
            std::function<void()> submit {};
            // 설정이 바뀌면 키보드가 떠 있는 중에도 적용하고 연결을 다시 세운다.
            std::function<void(const text_input_options&)> configure {};
            // 이 칸은 상한(`text_limit`) 때문에 IME 입력을 받지 못한다. 상한을 넘는 칸에 초점이 섰거나 칸의 글이
            // 상한을 넘게 됐을 때, 그리고 상한을 넘기는 IME 입력을 버렸을 때 부른다. 읽기 전용 칸은 알리지 않는다.
            std::function<void(text_input_target)> over_limit {};
            // 앱이 글을 바꿔 조합을 버렸거나, 칸이 읽기 전용이라 확정을 버렸다. `set_state`로 앱의 글을 넘긴 뒤에 부른다. 상태만 바꾸면 자기 조합 버퍼를
            // 이어 가는 IME가 있어, 연결을 다시 시작해 버퍼까지 비우게 한다. 비어 있으면 상태만 넘긴다.
            std::function<void()> restart {};
            // 이 platform이 주고받을 수 있는 글의 상한이다 (modified UTF-8 byte). 기본값은 GameTextInput의 버퍼에서 온다.
            // 글을 버퍼에 담지 않는 platform(iOS)은 막지 않는 값을 준다.
            std::size_t text_limit { ime_text_limit };
        };

        // 초점을 옮기기 전에 이전 칸의 확정 편집이 처리되기를 기다리는 한도다. 넘으면 그대로 옮긴다.
        //  - 앱이 그 편집을 처리한 tree를 내지 않아도 새 칸의 입력이 끝없이 막히지 않는다.
        static constexpr std::chrono::milliseconds focus_commit_wait { 500 };
        // 보낸 편집의 답(`text_input_document::applied_sequence`)이 오지 않을 때, 앱의 글을 믿기 전에 기다리는 한도다.
        //  - 앱이 편집을 실은 메시지를 아직 처리하지 않은 것을 표로 알면(`text_input_host::handled_ticket`) 한도를 넘겨도 기다린다.
        //    처리한 것을 알고도 번호가 0 그대로면, 조합이 없을 때는 기다리지 않고 앱의 글을 넘긴다 (`composition_overlay`).
        //  - 표를 모르는 host에서는 글과 번호가 편집을 보낼 때 그대로면 한도를 넘겨도 기다린다. 다만 번호가 0이면 새로 지은
        //    초안일 수 있어 한도를 지킨다.
        static constexpr std::chrono::milliseconds answer_wait { 500 };

        ime_session(text_input_host& host, platform platform);

        // 초점과 확정 글이 바뀌었을 수 있다. 바뀌었으면 IME에 넘긴다.
        //  - 조합 중에 앱의 글이 조합의 바탕과 달라졌으면 조합 글을 확정하지 않고 버린 뒤 앱의 글을 넘긴다. IME가 앞서
        //    보낸 편집을 앱이 아직 처리하지 않았으면 기다린다. 그 중간의 글은 앱이 바꾼 것이 아니다.
        //  - 처리 번호가 보낸 편집의 것도 마지막으로 본 것도 아니면 앱이 초안을 새로 지은 것이다. 기다리지 않고 넘긴다.
        //  - 초점이 텍스트 칸에 서면 키보드를 띄우고, 떠나면 내린다.
        void synchronize(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
        // 앱이 지정한 다음 칸에 실제로 초점을 보내기 직전에 묻는다.
        //  - 조합 중이면 이전 칸에 확정해 보낸다. 칸이 화면에 남아 있으면 앱이 처리할 때까지(`focus_commit_wait` 한도)
        //    거짓을 답하고, 사라졌으면 한 번 보내고 기다리지 않는다. 그 사이 읽기 전용이 된 칸에는 보내지 않는다.
        [[nodiscard]] bool prepare_focus_change(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
        // 확정 편집의 처리를 기다리는 끝이다. 기다리지 않으면 값이 없다. host는 늦어도 이때 깨어 `synchronize`를 다시 부른다.
        //  - 초점을 옮기기 전의 기다림과, 같은 칸에서 한도(`answer_wait`)까지만 하는 기다림이 함께 쓴다. 앱이 새 tree를 내지
        //    않으면 host를 깨울 것이 이 시각뿐이다. 시간으로 끝나지 않는 기다림에는 값이 없다.
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> focus_wait_deadline() const noexcept
        {
            return focus_ticket_ != 0 ? std::optional { focus_deadline_ } : edit_wake_;
        }
        // IME가 고친 상태다. 실제 교체 범위를 아는 입력기는 고치기 전 문서의 UTF-16 구간도 넘긴다.
        void accept(const ime_state& state, ime_span replaced = {});
        // 글을 바꿀 수 있는 입력을 `ticket`을 달아 input thread에 넘겼다 (`key_pressed_event::report_ticket`). 넘긴 뒤 같은 차례에
        // 부른다. 표가 0이면 아무 일도 없다.
        void note_key(std::uint64_t ticket);
        // input thread가 `ticket`까지의 입력을 처리했다 (`app_host::config::wake::key_report`). 다음 `synchronize` 전에 부른다.
        void note_input_report(std::uint64_t ticket);
        // 글을 바꾸는 메시지를 앱에 곧바로 보냈다 (붙여넣기, 잘라내기, 칸의 확정 동작). 보낸 뒤 같은 차례에 부른다.
        void note_posted_edit();
        // IME의 상태가 상한을 넘었다. 그 상태는 버려질 만큼 잘렸을 수 있어 읽지 않는다. 조합 중이었으면 마지막으로
        // 받은 조합 글을 확정하고, IME를 상한 안의 마지막 글로 되돌린다.
        void reject_oversized();
        // 창이 사라진다. 조합 중이면 확정하고 키보드를 내린다.
        void detach();
        // 시스템이 알린 키보드 표시 여부다. 사용자가 키보드를 내렸을 수 있다.
        void set_keyboard_visible(bool visible) noexcept;
        // 초점을 가진 칸을 다시 눌렀다. 키보드가 내려가 있으면 다시 띄운다.
        void request_keyboard();
        // 조합을 확정하고 IME의 조합 표시도 거둔다. 키보드는 유지한다.
        // 편집 메뉴를 열 때, 그리고 포인터 누름을 input thread에 넘기기 전에 host가 부른다.
        //  - 확정 글(`replace_all`)은 이 호출 안에서 host에 간다. 그 뒤에 앱이 놓은 caret은 다음
        //    `synchronize`가 IME에 넘긴다.
        void commit_composition();

        [[nodiscard]] bool composing() const noexcept;
        [[nodiscard]] std::optional<text_input_target> target() const noexcept;

    private:
        // 한 줄 칸에 온 IME 상태를 다듬은 결과다.
        enum class single_line_change
        {
            // 새로 들어온 글에 줄 바꿈도 탭도 없다. 그대로 받는다.
            none,
            // 붙여 넣은 글처럼 첫 줄만 남겼다.
            cut,
            // 줄 바꿈 하나만 들어왔다. Enter다.
            enter,
        };

        [[nodiscard]] std::optional<text::text_change> replacement_for(const text_input_document& before, const ime_state& state, ime_span replaced) const noexcept;
        void accept_clean(const ime_state& state, std::optional<text::text_change> replacement);
        // 보낸 편집을 앱이 아직 처리하지 않았는가다. 그동안의 `committed`는 앞선 편집까지만 실린 글이다. 거짓을 답하면
        // 기다리는 편집을 모두 놓은 뒤다.
        [[nodiscard]] bool awaiting_answer(const text_input_document& committed, std::chrono::steady_clock::time_point now);
        // 답을 모르는 입력을 보냈다. IME의 글을 앱의 글과 갈라 둔다. 글을 받는 칸이 없으면 거짓이다.
        [[nodiscard]] bool begin_overlay();
        // 갈려 있는 동안 앱의 글을 다시 본다.
        void follow_overlay(const text_input_document& committed, std::chrono::steady_clock::time_point now);
        // 지금 조합을 화면에 보인다. 갈려 있으면 앱의 글 위에 옮겨 보인다.
        void show_composition();
        // 조합 글을 확정하지 않고 버린다.
        void discard_composition();
        // 키보드를 이 상태로 둔다. 이미 그 상태면(띄운 것이면 종류까지 같으면) 부르지 않는다.
        void update_keyboard(bool show);
        // IME의 앞 글(`before`)에 견주어 새로 들어온 구간에 붙여넣기와 같은 규칙(`single_line_paste_text`)을 걸고 범위를
        // 맞춘다. 다듬었으면 조합 범위를 거둔다.
        [[nodiscard]] static single_line_change fit_single_line(const text_input_document& before, ime_state& state, std::optional<text::text_change>& replacement);
        // 조합을 지금 글로 확정하고 조합 표시를 거둔다. 칸이 읽기 전용이라 조합 글을 버렸으면 거짓이다.
        bool finish_composition();
        void send(const text_input_document& document);
        void report_over_limit();
        // 확정 글을 보내고 IME가 가진 글(`document_`)로 삼는다. 바탕은 그 전의 `document_`다.
        //  - 칸이 읽기 전용이면 아무것도 바꾸지 않고 거짓이다. IME는 버린 글을 아직 들고 있다 (`restore_dropped`).
        [[nodiscard]] bool post_document(const text_input_document& document, bool written, std::optional<text::text_change> replacement);
        // 버린 확정이 있던 IME를 `document_`로 되돌리고, 자기 조합 버퍼를 이어 가지 않게 연결을 다시 시작한다.
        void restore_dropped();

        text_input_host* host_;
        platform platform_ {};
        std::optional<text_input_target> target_ {};
        // IME가 지금 가진 확정 글이다 (마지막으로 넘겼거나 IME에서 받은 것). 조합 중에는 그 조합의 바탕이다.
        text_input_document document_ {};
        // 앱에서 마지막으로 본 확정 글이다. 이것이 바뀌어야 IME에 넘긴다.
        text_input_document observed_ {};
        // 조합 중인 글 전체다. 초점이 옮겨 가면 이것으로 확정한다.
        text_input_document composed_ {};
        // 조합 중인 구간이다 (`composed_`의 byte offset).
        std::size_t composing_begin_ { 0 };
        std::size_t composing_end_ { 0 };
        // 이 조합이 글을 썼는가다. 있던 글에 조합 구간만 씌운 것과 가린다 (`composition_overlay::commit`).
        bool composition_written_ { false };
        // 조합 도중 여러 번 바꾼 구간을 확정 전 문서(document_) 기준으로 합친다.
        std::optional<text::text_change> composition_replacement_ {};
        // 보내고 답을 받지 못한 편집이다 (보낸 차례). 마지막 번호가 돌아오기 전의 snapshot은 앞선 편집의 중간 결과다.
        std::vector<composition_overlay::change> pending_edits_ {};
        released_edits released_ {};
        // IME의 글이 앱의 글과 갈려 있는 동안 조합과 확정을 앱의 글 위에 짓는다. 그동안 `pending_edits_`는 비어 있다.
        composition_overlay overlay_ {};
        // 앱에서 마지막으로 본 처리 번호와, 답을 기다리는 동안 그 번호에 실려 온 글이다. 둘 다 그대로면 앱은 아직 처리하지 않았다.
        std::uint64_t seen_sequence_ { 0 };
        std::u8string seen_text_ {};
        // 답을 기다리는 한도와, 그 한도에 host를 깨울 시각이다 (한도로 끝나는 기다림일 때만).
        std::chrono::steady_clock::time_point answer_deadline_ {};
        std::optional<std::chrono::steady_clock::time_point> edit_wake_ {};
        std::uint64_t focus_ticket_ {};
        // `focus_ticket_`을 기다리는 끝이다.
        std::chrono::steady_clock::time_point focus_deadline_ {};
        bool composing_ { false };
        bool keyboard_shown_ { false };
        // 초점을 가진 칸이 암호 칸인가, 그리고 지금 키보드가 어느 종류로 섰는가다.
        bool secret_ { false };
        bool keyboard_secret_ { false };
        // 초점 칸이 여러 줄 칸인가. 참이면 IME의 줄 바꿈을 걷어 내지 않는다.
        bool multiline_ { false };
        // 키보드를 마지막으로 세울 때의 그 값이다 (`configure`를 다시 부를 계기).
        bool configured_multiline_ { false };
        // 초점 칸의 글이 상한을 넘어 IME에 넘기지 않은 상태인가, 그리고 그것을 알렸는가다.
        bool over_limit_ { false };
        bool over_limit_reported_ { false };
        std::optional<text_input_options> options_ {};
    };
}

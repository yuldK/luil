#pragma once

#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace luil {
    // 플랫폼 IME가 동기로 읽고 쓰는 그림자 문서다.
    //
    // IME(TSF, Android의 InputConnection)는 글과 선택을 **그 자리에서** 읽고 쓰기를 요구하는데
    // 글 상태는 logic thread 소유이고 UI thread에는 snapshot으로만 온다. 그래서 초점을 가진
    // 칸 **하나**의 사본을 UI thread가 갖는다. 확정된 글의 진실은 언제나 logic에 있다.
    struct text_input_document
    {
        std::u8string text {};
        // UTF-8 byte offset이다. 플랫폼마다 단위가 다르다 (TSF는 UTF-16 ACP).
        std::size_t caret { 0 };
        std::size_t anchor { 0 };
        std::uint64_t applied_sequence { 0 };
        // 암호 칸의 문서다. Android는 암호 키보드를 띄우고, TSF에는 이 문서를 넘기지 않는다.
        bool secret { false };
        // 여러 줄 칸의 문서다 (`text_input_snapshot::multiline`). Android는 여러 줄 키보드를 띄우고 IME가 넣은 줄 바꿈을
        // 글로 둔다 — 한 줄 칸은 그것을 걷어 내고 Enter로 보낸다.
        bool multiline { false };
        bool read_only { false };
        // 요소가 글을 답하다 던져 임시로 읽기 전용을 답했다. 실제로 비어 있는 읽기 전용 칸과 구별한다.
        bool read_failed { false };

        // 번호와 칸 종류, 읽기 실패 표식은 문서의 내용이 아니다.
        [[nodiscard]] bool operator==(const text_input_document& other) const
        {
            return text == other.text && caret == other.caret && anchor == other.anchor && read_only == other.read_only;
        }
    };

    // 플랫폼 IME가 앱에 묻고 알리는 창구다 (TSF, Android). UI thread에서만 불린다.
    //  - 조합 중의 글은 `post_composition`으로 화면에만 보이고, 확정되면 `post_edit`의
    //    편집 하나(`insert`나 `replace_all`)로 초안이 바뀐다. 조합 단계가 undo 기록에 쌓이지 않는다
    //    (docs/concepts/text-input.md).
    //  - 앱의 글이 이긴다. 조합 중에 앱이 칸의 글을 바꾸면 조합 글을 버리고 앱의 글을 IME에 싣는다. `replace_all`에는
    //    바탕 글(`text_edit_request::base`)을 달아, 아직 보지 못한 앱의 변경도 덮지 않는다.
    class text_input_host
    {
    public:
        text_input_host() = default;
        text_input_host(const text_input_host&) = delete;
        text_input_host(text_input_host&&) = delete;
        text_input_host& operator=(const text_input_host&) = delete;
        text_input_host& operator=(text_input_host&&) = delete;
        virtual ~text_input_host() = default;

        // 지금 초점을 가진 텍스트 칸이다. 없으면 nullopt다.
        [[nodiscard]] virtual std::optional<text_input_target> focused_text_target() const = 0;
        // 그 칸의 확정된 글이다.
        [[nodiscard]] virtual text_input_document committed_document() const = 0;
        // 키보드 설정은 문서와 별도로 동기화한다. 기존 Windows host는 기본값을 쓴다.
        [[nodiscard]] virtual text_input_options input_options() const
        {
            return {};
        }
        // 문서의 byte 구간이 그 칸이 사는 표면에서 차지하는 자리다 (물리 픽셀, 표면 좌표).
        // 후보 창이 조합 글자 밑에 붙는 근거다. offset은 넘긴 문서 기준이다 — 조합 중에는
        // 문서가 칸의 확정 글보다 길다. 알 수 없으면 nullopt다.
        [[nodiscard]] virtual std::optional<rect_f> text_rect(const text_input_document& document, std::size_t begin, std::size_t end) const = 0;
        // logic으로 보낸다.
        virtual void post_composition(text_composition_event event) = 0;
        virtual void post_edit(text_edit_request request) = 0;

        // 모바일은 이전 칸의 조합이 앱에 반영될 때까지 IME 연결을 바꾸지 않는다.
        virtual void retain_ime_target() {}
        [[nodiscard]] virtual bool retained_input_editable() const
        {
            return true;
        }
        // 붙들어 둔 이전 칸이 아직 화면에 있고 그 사이 읽기 전용이 됐는가다.
        //  - 사라진 칸은 거짓이다. 사라진 칸의 조합 글은 버리지 않고 앱의 초안에 한 번 확정해 보낸다.
        [[nodiscard]] virtual bool retained_input_read_only() const
        {
            return false;
        }
        [[nodiscard]] virtual std::optional<std::uint64_t> post_focus_commit(text_edit_request request)
        {
            post_edit(std::move(request));
            return 0;
        }
        [[nodiscard]] virtual bool awaiting_focus_commit(std::uint64_t) const
        {
            return false;
        }

        // 앱 inbox가 지금까지 받은 마지막 메시지의 표다 (`app_host::post_app_message_ticketed`의 표와 같은 수다). 모르면 0이다.
        //  - 보낸 편집의 표를 따로 받지 않아도, 보낸 직후의 이 값까지 처리한 tree에는 그 편집이 처리돼 있다.
        [[nodiscard]] virtual std::uint64_t posted_ticket() const
        {
            return 0;
        }
        // `committed_document`의 글을 실은 tree를 짓기 전에 앱이 처리한 표다. 모르면 0이다. 표를 모르는 host에서는 처리 번호와
        // 시간으로만 가린다.
        [[nodiscard]] virtual std::uint64_t handled_ticket() const
        {
            return 0;
        }
    };
}

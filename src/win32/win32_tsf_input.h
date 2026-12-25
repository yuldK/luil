#pragma once

#include "host/text_input_host.h"
#include "luil/ui/ui_interaction.h"

#include <textstor.h>
#include <windows.h>

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace luil::win32 {
    // TSF가 동기로 읽고 쓰는 그림자 문서다. 플랫폼을 가리지 않는 문서와 같다
    // (`text_input_document`, host/text_input_host.h). TSF는 `GetText`·`GetSelection`·`SetText`를
    // **그 자리에서** 처리하기를 요구한다. offset은 UTF-8 byte라 TSF의 ACP(UTF-16)와 다르다.
    using shadow_document = text_input_document;

    // ACP는 **UTF-16 코드 단위** 개수다.
    // 그림자는 UTF-8이라 경계를 옮겨 주지 않으면 조합이 엉뚱한 자리에 들어간다.
    // 범위를 벗어난 값은 끝으로 자른다.
    [[nodiscard]] long acp_length(std::u8string_view text) noexcept;
    [[nodiscard]] long acp_from_utf8(std::u8string_view text, std::size_t byte_offset) noexcept;
    [[nodiscard]] std::size_t utf8_from_acp(std::u8string_view text, long acp) noexcept;

    // TSF session이 앱에 묻고 알리는 창구다. 플랫폼을 가리지 않는 창구(`text_input_host`)에
    // TSF가 쓰는 화면 좌표를 더한다. `surface_tsf_host`가 구현하고 UI thread에서만 불린다.
    struct tsf_host : text_input_host
    {
        // 그림자 문서의 byte 구간이 화면(스크린 좌표)에서 차지하는 자리다.
        // 후보 창이 조합 글자 밑에 붙는 근거다.
        // offset은 넘긴 document 기준이다 — 조합 중에는 문서가 element의
        // 확정 글보다 길어서, 문서를 함께 넘기지 않으면 잴 수 없다.
        // 알 수 없으면 nullopt다.
        [[nodiscard]] virtual std::optional<RECT> text_screen_rect(const shadow_document& document, std::size_t begin, std::size_t end) const = 0;

        // TSF는 화면 좌표만 쓴다. 표면 좌표를 아는 host는 이것도 낸다.
        [[nodiscard]] std::optional<rect_f> text_rect(const shadow_document& document, std::size_t begin, std::size_t end) const override
        {
            static_cast<void>(document);
            static_cast<void>(begin);
            static_cast<void>(end);
            return std::nullopt;
        }
    };

    // 창 하나가 갖는 TSF 연결이다.
    // `ITfThreadMgr2` → `ITfDocumentMgr` → `ITfContext` → `ITextStoreACP2` 한
    // 벌이며, 초점이 옮겨 가면 문서를 바꾸는 대신 그림자 내용을 갈아 끼운다.
    //  - 박스마다 COM 객체를 만들지 않는다.
    //
    // COM STA가 이미 잡혀 있어야 한다 (`main.cpp`의 `CoInitializeEx`).
    class tsf_input_session
    {
    public:
        // 실패하면 nullptr다.
        // 그 경우 앱은 TSF 없이 `WM_CHAR` 경로만으로 동작한다.
        [[nodiscard]] static std::unique_ptr<tsf_input_session> create(HWND window, tsf_host& host);

        tsf_input_session(const tsf_input_session&) = delete;
        tsf_input_session(tsf_input_session&&) = delete;
        tsf_input_session& operator=(const tsf_input_session&) = delete;
        tsf_input_session& operator=(tsf_input_session&&) = delete;
        ~tsf_input_session();

        // 앱이 보낸 편집의 번호(`text_edit_request::sequence`)를 돌려주지 않을 때, 앱의 글을 믿기 전에 기다리는 한도다.
        // 번호를 옮기지 않거나 편집을 버리는 앱에서도 옛 그림자가 남지 않는다.
        //  - 번호를 돌려준 초안의 글과 번호가 편집을 보낼 때 그대로면 한도를 넘겨도 기다린다 (`synchronize`).
        //  - host가 표를 알면(`text_input_host::handled_ticket`) 앱이 편집을 처리한 때부터 센다. 처리하기 전에는 한도가 없다.
        //    처리하고도 번호가 0 그대로면, 조합이 없을 때는 기다리지 않고 앱의 글을 싣는다 (`composition_overlay`).
        static constexpr std::chrono::milliseconds acknowledge_wait { 500 };

        // 초점과 글이 바뀌었을 수 있다.
        // 매 frame 불러도 값이 그대로면 아무 일도 없다.
        //  - 조합 중에 앱의 글이 조합의 바탕과 달라졌으면 조합을 끝내고(조합 글은 버린다) 앱의 글을 싣는다. 조합을 먼저
        //    끝내므로 TIP은 조합 도중에 글이 밑에서 바뀌는 것을 보지 않는다.
        //  - 이 session이 보낸 편집을 앱이 아직 처리하지 않았으면 기다린다. TIP은 앞 음절의 확정과 다음 음절의 조합을 한
        //    키에 이어서 내므로, 그 사이의 글은 앱이 바꾼 것이 아니라 옛것이다. 앱이 오래 멈춰도 글과 번호가 그대로인 동안은
        //    그렇다. 앱이 답하거나, 다른 글을 싣거나, 초안을 새로 짓거나, 초점이 칸을 떠나면 끝난다.
        void synchronize(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

        // 시간으로 끝나는 기다림의 끝이다. 늦어도 이때 `synchronize`를 다시 불러야 한다. 시간으로 끝나지 않으면 nullopt다.
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> wait_deadline() const;
        // 창에 거는 그 기다림의 타이머다. 기다림이 끝날 때 frame이 온다는 보장이 없어(커서 깜빡임을 끈 창) 스스로 깨어난다.
        //  - 위의 끝이 바뀔 때마다 session이 걸고 푼다. 창의 `WM_TIMER`에 이 번호가 오면 표면이 `wait_elapsed`를 부른다.
        static constexpr UINT_PTR wait_timer_id { 7 };
        void wait_elapsed();

        // 이 session이 붙은 HWND의 keyboard focus 수명이다.
        // focus를 잃으면 진행 중인 조합을 TSF를 통해 끝내고 문서를 떼며,
        // 다시 얻어도 host의 논리 text focus가 없으면 문서를 붙이지 않는다.
        void set_window_focused(bool focused);

        // `WM_KEYDOWN`·`WM_KEYUP`을 TIP에 먼저 준다.
        // true면 TIP이 먹었으므로 앱은 그 키를 처리하지 않는다.
        [[nodiscard]] bool handle_key(UINT message, WPARAM word_parameter, LPARAM long_parameter);

        // 입력기가 먹지 않아 창의 글자 경로로 보낸 글자다. 조합을 끝낸 Space가 대표적이다. 보낸 **뒤에** 부른다.
        //  - 그 글자는 controller와 앱을 거쳐 늦게 돌아온다. 그 전에 다음 음절을 시작하면 조합이 그 글자가 없는 글 위에
        //    서고, 돌아온 글자를 앱이 바꾼 글로 읽게 된다. 그래서 그림자에 먼저 넣고 돌아오기를 기다린다.
        //  - 글자에는 처리 번호가 없다. 앱이 버린 글자를 오래 기다리지 않도록, 조합이 없을 때는 앱이 앞서 답하는 데 걸린
        //    시간을 보아 짧게 기다린다.
        //  - 글자에 표(`character_typed_event::report_ticket`)를 달았으면 함께 넘긴다. 그러면 시간으로 짐작하지 않고 앱이
        //    처리했는지를 표로 안다 (`note_key`).
        void note_typed_character(char32_t character, std::uint64_t ticket = 0);

        // 입력기가 먹지 않아 input thread로 보낸 키다. 보낸 **뒤에** 부른다. `ticket`은 그 키의 `report_ticket`이다.
        //  - Enter, 붙여넣기, 화살표, 실행 취소의 결과는 앱을 거쳐야 안다. 답이 오기 전에 시작한 조합은 앱이 바꾼 글로 보고
        //    버리지 않고, 답으로 온 글과 caret 위로 옮긴다. TIP의 문서는 조합이 끝날 때까지 그대로 둔다 (`composition_overlay`).
        //  - host가 표(`posted_ticket`, `handled_ticket`)를 모르면 다음 `synchronize`에서 기다림이 끝난다.
        void note_key(std::uint64_t ticket);
        // input thread가 표를 단 키나 글자를 처리했다 (`app_host::wake_signals::key_report`). 다른 session의 표여도 된다.
        void note_input_report(std::uint64_t ticket);
        // UI thread가 이 칸의 글을 바꾸는 메시지를 앱에 곧바로 보냈다 (붙여넣기와 잘라내기의 결과). 보낸 뒤에 부른다.
        void note_posted_edit();

        // 진행 중인 조합을 TSF를 통해 확정한다. 조합이 없으면 아무 일도 없다.
        // 확정 글(`replace_all`)과 조합 표시 해제를 **이 호출 안에서** host에 보낸다.
        //  - 표면이 포인터 누름을 input thread에 넘기기 전에 부른다. 그래야 누름이 낸
        //    caret 이동이 확정 글 뒤에 앱에 닿는다 (초점 상실과 같은 확정이다).
        void commit_composition();

        // 조합 중이면 `WM_CHAR`를 흘리지 않는다.
        //  - 확정 글은 TSF가 이미 보냈다.
        [[nodiscard]] bool composing() const noexcept;

        // 이 session의 document manager가 현재 TSF focus인지다.
        // focus 수명 회귀 test와 창별 focus 양보 확인에 쓴다.
        [[nodiscard]] bool owns_tsf_focus() const noexcept;

    private:
        class implementation;
        explicit tsf_input_session(std::unique_ptr<implementation> impl) noexcept;
        friend void start_session_composition_for_test(tsf_input_session& session);

        std::unique_ptr<implementation> impl_ {};
    };

    // --- 회귀 test 전용 ---
    // text store는 구현 파일 안에서만 살고 TSF manager를 거치지 않으면 얻을 수
    // 없다. sink 계약(identity·mask)을 COM 경계에서 직접 재도록 최소 창구만 연다.

    // 참조 1을 들고 온다. 다 쓰면 `Release`로 놓는다.
    [[nodiscard]] ITextStoreACP2* create_text_store_for_test(tsf_host& host);
    // 초점 이동을 흉내 내 sink 알림 경로를 두드린다.
    // `create_text_store_for_test`가 만든 store에만 쓴다.
    void reset_text_store_document_for_test(ITextStoreACP2& store, std::optional<text_input_target> target, shadow_document document);
    // TIP 없이 session의 store에 조합이 시작된 것처럼 알린다 (`OnStartComposition`).
    // 글은 바꾸지 않으므로 그림자의 지금 글이 곧 조합 글이다.
    void start_session_composition_for_test(tsf_input_session& session);
}

#pragma once

#include "host/text_input_host.h"
#include "luil/ui/ui_element_id.h"
#include "luil/ui/ui_interaction.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// 입력기가 보는 글의 계산이다 (docs/concepts/text-input.md의 "macOS 입력기"). AppKit을 모르게 둔다 — core test로 돌린다.
namespace luil::macos {
    // 초점을 가진 텍스트 칸 하나다. 같은 대상(`text_input_target`)을 쓰는 다른 칸과 섞이지 않게 요소로 가른다.
    struct text_field
    {
        std::u8string surface {};
        ui_element_id element {};

        [[nodiscard]] bool operator==(const text_field&) const = default;
    };

    // 글 안의 구간이다 (UTF-8 byte, `end`는 뺀다).
    struct text_span
    {
        std::size_t begin { 0 };
        std::size_t end { 0 };

        [[nodiscard]] bool operator==(const text_span&) const noexcept = default;
    };

    // AppKit의 구간(`NSRange`, UTF-16)을 옮긴다. 글을 넘으면 nullopt다. "없음"(`NSNotFound`)은 글보다 커서 함께 걸린다.
    //  - 서로게이트 짝 가운데를 가리키는 끝은 그 글자 앞으로 간다.
    [[nodiscard]] std::optional<text_span> utf8_span(std::u8string_view text, std::size_t location, std::size_t length) noexcept;

    // `[begin, end)`를 `text`로 바꾼 문서다 (UTF-8 byte). caret은 넣은 글의 끝에 서고 선택은 없다. 글을 넘는 자리는 끝으로 자른다.
    [[nodiscard]] text_input_document replace_text(const text_input_document& document, std::size_t begin, std::size_t end, std::u8string_view text);

    // 서 있는 조합을 지금 초점 칸에서 이어 가는가. 거짓이면 그 칸의 글 위에 새로 세운다.
    //  - 대상이 같아도 요소가 다르면 다른 칸이다. 그대로 이으면 앞 칸의 글이 새 칸에 보인다.
    [[nodiscard]] bool continues_composition(text_input_target target, const text_field& field, text_input_target focused_target, const text_field& focused_field) noexcept;

    // 입력기가 준 글에서 그 칸에 넣을 부분이다. 한 줄 칸은 붙여넣기와 같은 규칙이다 (`single_line_paste_text`).
    [[nodiscard]] std::u8string_view fitting_text(const text_input_document& document, std::u8string_view text) noexcept;

    // 글 전체를 `document`로 바꾸는 편집이다. `base`는 바꾸기 전에 입력기가 본 글이다. 초안이 그 글이 아니면 앱의 글이 남는다
    // (`text_edit_request::base`).
    [[nodiscard]] text_edit_request replacement_request(text_input_target target, const text_input_document& base, const text_input_document& document, std::uint64_t sequence);

    // 확정했지만 아직 tree에 실려 돌아오지 않은 글이다.
    //  - 확정 편집은 logic thread를 거쳐 돌아온다. 입력기는 앞 음절의 확정과 다음 음절의 조합을 한 키에 이어서 보내므로, 그 사이의
    //    확정 글(tree)에는 방금 친 음절이 없다. 그 글 위에 조합을 세우면 앞 음절이 화면에서 사라진다.
    //  - host는 조합의 바탕이 이 글과 달라지면 앱이 글을 바꾼 것으로 보고 조합을 버린다. 그래서 늦게 돌아온 자기 입력을 앱의
    //    변경으로 답하지 않아야 한다. 답을 읽는 규칙은 Windows의 입력기 연결과 같다 (docs/concepts/text-input.md).
    class committed_shadow
    {
    public:
        // 편집 번호가 돌아오기를 기다리는 한도다. 번호를 옮기지 않거나 편집을 버리는 앱에서도 옛 그림자가 남지 않는다.
        //  - tree의 글과 번호가 편집을 보낼 때 그대로면 앱이 아직 처리하지 않은 것이라 한도를 넘겨도 기다린다. 번호가 0이면 새로
        //    지은 초안과 구별되지 않아 한도를 지킨다.
        static constexpr std::chrono::milliseconds acknowledge_wait { 500 };
        // 번호 없는 글자(`note_typed`)만 남았을 때의 한도다. 앱이 버린 글자에는 답이 없어 짧게 둔다. 그 글자 위에 선 조합이 있으면
        // 글이 바뀔 때까지 기다린다.
        static constexpr std::chrono::milliseconds typed_wait { 100 };

        // 확정 편집 하나를 보낸다. `document`는 그 편집을 적용한 글이다. 편집에 달 번호(`text_edit_request::sequence`)를 돌려준다.
        //  - `committed`는 보내기 전에 본 그 칸의 tree의 글이다. 모르면(초점이 이미 떠났다) 비운다.
        //  - `base`는 편집이 딛고 선 글이다 (`resolve`가 답했던 글). 아직 돌아오지 않은 글자 위에 섰으면 그 글자의 답도 이어 기다린다.
        [[nodiscard]] std::uint64_t record(const text_field& field, text_input_document document, std::chrono::steady_clock::time_point now, const text_input_document& committed = {}, std::optional<std::u8string_view> base = std::nullopt);
        // 조합을 거치지 않고 글자 경로로 보내는 글자다 (조합을 끝낸 Space, 영문, Backspace). `committed`는 보내기 전에 본 tree의 글이다.
        //  - 그 글자도 늦게 돌아온다. 그림자에 먼저 넣지 않으면 그 사이에 시작한 조합이 글자가 없는 글 위에 선다.
        void note_typed(const text_field& field, char32_t character, const text_input_document& committed, std::chrono::steady_clock::time_point now);
        // 입력기가 볼 글이다. 그 칸으로 보낸 입력이 돌아오지 않았으면 그림자, 아니면 `committed`(tree의 글)다.
        //  - 읽기 전용 칸은 늘 `committed`다. 그 칸으로 가는 편집은 버려진다.
        //  - `base`는 그 칸에서 조합 중이면 조합의 바탕이다. 앱이 글을 바꾸지 않은 동안은 바탕과 같은 글을 답한다. 기한이 지난 글자를
        //    빼고 선 조합에 그 글자를 되살려 답하면, 앱이 바꾸지 않은 글을 바꾼 것으로 읽게 된다.
        [[nodiscard]] text_input_document resolve(const text_field& field, text_input_document committed, std::chrono::steady_clock::time_point now, std::optional<std::u8string_view> base = std::nullopt) const;

    private:
        struct sent_input
        {
            // 번호 없는 글자는 0이다.
            std::uint64_t sequence { 0 };
            // 그 입력까지 적용한 글이다.
            std::u8string text {};
        };
        struct pending_input
        {
            text_field field {};
            // 보낸 입력을 모두 적용한 글이다.
            text_input_document document {};
            std::vector<sent_input> inputs {};
            // `inputs`를 보내기 전에 본 tree의 글과 번호다.
            std::u8string seen_text {};
            std::uint64_t seen_sequence { 0 };
            std::chrono::steady_clock::time_point deadline {};
            std::chrono::steady_clock::time_point typed_deadline {};
        };
        struct progress
        {
            // tree에 실려 돌아온 입력의 수다.
            std::size_t answered { 0 };
            // 나머지의 답을 아직 기다리는가다.
            bool waiting { false };
        };

        [[nodiscard]] progress progress_of(const text_field& field, const text_input_document& committed, std::chrono::steady_clock::time_point now, std::optional<std::u8string_view> base) const;
        // 그 칸의 기다림을 잇거나 새로 연다.
        [[nodiscard]] pending_input& open(const text_field& field, const text_input_document& committed, std::chrono::steady_clock::time_point now, std::optional<std::u8string_view> base);

        std::optional<pending_input> pending_ {};
        std::uint64_t sequence_ { 0 };
    };
}

#pragma once

#include "host/text_input_host.h"
#include "luil/ui/ui_element_id.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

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

    // 확정했지만 아직 tree에 실려 돌아오지 않은 글이다.
    //  - 확정 편집은 logic thread를 거쳐 돌아온다. 입력기는 앞 음절의 확정과 다음 음절의 조합을 한 키에 이어서 보내므로, 그 사이의
    //    확정 글(tree)에는 방금 친 음절이 없다. 그 글 위에 조합을 세우면 앞 음절이 화면에서 사라진다.
    class committed_shadow
    {
    public:
        // 편집 번호가 돌아오기를 기다리는 한도다. 번호를 옮기지 않거나 편집을 버리는 앱에서도 옛 그림자가 남지 않는다.
        static constexpr std::chrono::milliseconds acknowledge_wait { 500 };

        // 확정 편집 하나를 보낸다. `document`는 그 편집을 적용한 글이다. 편집에 달 번호(`text_edit_request::sequence`)를 돌려준다.
        [[nodiscard]] std::uint64_t record(text_field field, text_input_document document, std::chrono::steady_clock::time_point now);
        // 입력기가 볼 글이다. 그 칸의 확정 편집이 돌아오지 않았으면 그림자, 아니면 `committed`(tree의 글)다.
        //  - 읽기 전용 칸은 늘 `committed`다. 그 칸으로 가는 편집은 버려진다.
        [[nodiscard]] text_input_document resolve(const text_field& field, text_input_document committed, std::chrono::steady_clock::time_point now) const;

    private:
        struct pending_edit
        {
            text_field field {};
            text_input_document document {};
            std::uint64_t sequence { 0 };
            std::chrono::steady_clock::time_point deadline {};
        };

        std::optional<pending_edit> pending_ {};
        std::uint64_t sequence_ { 0 };
    };
}

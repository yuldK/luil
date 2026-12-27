#pragma once

#include "host/text_input_host.h"
#include "luil/ui/ui_element.h"
#include "macos/ime_document.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

// 초점 칸의 확정 글을 앱의 요소에 묻는 자리다. macOS와 iOS host가 함께 쓰고, AppKit·UIKit을 몰라 core test로 돈다.
namespace luil::macos {
    // 속성만 묻는 쪽도 같은 예외 처리를 받는다. 이때 두 끝점은 원문에서의 선택이고 본문은 복사하지 않는다.
    enum class text_read
    {
        document,
        properties,
    };

    // 요소가 던지면 무엇이 든 칸인지 모른다 (Windows `surface_tsf_host::committed_document`와 같은 규칙).
    //  - 읽기 전용인 빈 글로 답한다. 쓸 수 있는 빈 글로 답하면 다음 확정이 그 위에 선다.
    //  - 암호 칸인가는 그 칸의 마지막 답을 따르고, 답한 적이 없으면 암호 칸으로 본다. 암호 칸이 아니라고 답하면 암호가 입력기에
    //    넘어가고, 언제나 암호 칸이라고 답하면 한 번 던진 보통 칸의 조합이 끊긴다.
    class focused_text
    {
    public:
        // `ask`가 요소의 `text_input`을 부른다. 던지면 `report`를 한 번 부른다.
        template<typename ask_type, typename report_type>
        [[nodiscard]] text_input_document read(const text_field& field, ask_type&& ask, report_type&& report, const text_read content = text_read::document)
        {
            const bool answered_here { answered_.has_value() && answered_->field == field };
            try
            {
                const std::optional<text_input_snapshot> value { ask() };
                interrupted_ = false;
                if (value.has_value() == false)
                    return {};
                answered_ = answer { field, value->secret, value->multiline };
                const std::u8string_view text { content == text_read::document ? value->text : std::u8string_view {} };
                return { std::u8string { text }, value->caret, value->anchor, value->applied_sequence, value->secret, value->multiline, value->read_only };
            }
            catch (...)
            {
                report();
            }
            interrupted_ = answered_here;
            text_input_document unknown {};
            unknown.read_only = true;
            unknown.read_failed = true;
            unknown.secret = answered_here == false || answered_->secret;
            return unknown;
        }

        // 초점이 선 텍스트 칸이 없다.
        [[nodiscard]] text_input_document none() noexcept
        {
            interrupted_ = false;
            return {};
        }

        // 초점은 텍스트 칸에 섰는데 tree에 그 요소가 없다. 글은 비었고, 여러 줄 칸인가와 암호 칸인가는 그 칸의 마지막 답을 따른다.
        //  - 한 줄 칸이라고 답하면 확정을 기다리는 동안 키 없이 온 여러 줄 글이 첫 줄만 남는다.
        //  - 암호 칸이 아니라고 답하면 그동안 친 암호가 입력기로 가고 보안 입력이 꺼진다.
        //  - 답한 적이 없으면 암호 칸이 아닌 한 줄 칸으로 본다.
        [[nodiscard]] text_input_document missing(const text_field& field) noexcept
        {
            text_input_document document { none() };
            if (answered_.has_value() && answered_->field == field)
            {
                document.secret = answered_->secret;
                document.multiline = answered_->multiline;
            }
            return document;
        }

        // 마지막 답이 앞서 글을 답한 적이 있는 칸의 예외다. 그 답의 읽기 전용은 앱이 정한 것이 아니다.
        //  - host는 서 있는 조합과 키보드를 그대로 두고, 다시 답할 때 맞춘다.
        [[nodiscard]] bool interrupted() const noexcept
        {
            return interrupted_;
        }

    private:
        struct answer
        {
            text_field field {};
            bool secret { false };
            bool multiline { false };
        };

        // 글을 답한 마지막 칸이다.
        std::optional<answer> answered_ {};
        bool interrupted_ { false };
    };

    // 누름·하드웨어 키·활성 상실·편집 메뉴에 앞서 서 있는 조합을 확정한다. iOS host가 `android::ime_session`으로 부른다.
    //  - 칸이 글을 답하다 던지면 조합을 그대로 둔다. 그때의 읽기 전용 답 위에서 확정하면 조합 글을 버린다. 다시 답할 때
    //    맞추고, 초점이 떠나면 그 길로 확정한다.
    template<typename session_type>
    void commit_answered_composition(session_type& session, const text_input_host& host, const focused_text& text)
    {
        if (session.composing() == false)
            return;
        static_cast<void>(host.committed_document());
        if (text.interrupted() == false)
            session.commit_composition();
    }
}

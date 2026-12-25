#pragma once

// 두 데모가 함께 쓰는 서식 있는 글 칸이다 (docs/rich-edit-design.md). 편집 상태와 서식 presenter를 들고, 칸·도구 막대·상태 글을
// 짓는다. 페이지는 kind와 편집 대상, 조합 상태만 넘긴다.
//  - 도구 막대 토글과 칸의 Ctrl+B·I·U·K가 같은 메시지(`rich_text_command_intent`)를 낸다.
//  - 서식 복사·붙여넣기(docs/rich-edit-exchange-design.md)는 단추와 칸의 키가 같은 메시지를 낸다. 견본이 클립보드 요청을 지어
//    쥐고, host를 쥔 셸이 `post_clipboard_request`로 넣는다. 상태 글과 잘라내기의 지우기는 host가 받은 뒤에 정한다. 붙여넣기 답은 표식(`rich_text_clipboard_tag`)으로 갈라 `rich_text_clipboard_intent`로 온다.
//  - 상태 글은 label로 그려 UIA Name과 화면으로 되읽는다.

#include "demo/sentence.h"

#include "luil/text/text_edit.h"
#include "luil/ui/app_message.h"
#include "luil/ui/check_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/rich_text.h"
#include "luil/ui/rich_text_commands.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_events.h"
#include "luil/ui/ui_interaction.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace demo {
    // 서식 명령 하나다. 도구 막대 토글과 칸의 키 처리기가 낸다.
    struct rich_text_command_intent
    {
        luil::rich_text_command command { luil::rich_text_command::bold };
    };

    // 서식 칸의 세로 스크롤이다 (논리 픽셀). 위치는 앱 상태다.
    struct rich_text_scroll_intent
    {
        float delta { 0.0f };
    };

    struct rich_text_scroll_to_intent
    {
        float offset { 0.0f };
    };

    // 링크 토글이 거는 고정 주소다. 데모는 주소를 받는 대화 상자 없이 이 주소를 걸고, 켜져 있으면 걷는다.
    inline constexpr std::u8string_view rich_text_link_address { u8"https://example.com/" };

    // 서식 칸이 청한 클립보드 답을 가르는 표식이다 (`clipboard_data_paste_request::tag`, docs/rich-edit-exchange-design.md).
    //  - 그림 붙여넣기의 답(표식 0)과 같은 `make_clipboard_data_message`로 오므로 셸이 이 값으로 갈라 짓는다.
    inline constexpr std::uint32_t rich_text_clipboard_tag { 0x72696368u };

    // 서식 칸이 청한 클립보드 답이다. 셸이 표식을 보고 이 메시지로 짓는다.
    struct rich_text_clipboard_intent
    {
        luil::clipboard_data data {};
    };

    class rich_text_sample
    {
    public:
        rich_text_sample()
        {
            // 서식 넷과 링크 하나가 걸린 견본 글이다. 처음 화면에서 구간과 링크가 보이고 상태 글이 그것을 센다.
            const std::u8string text { u8"굵게 기울임 밑줄 코드 링크\n범위를 골라 도구 막대나 Ctrl+B·I·U·K로 서식을 켜고 끈다." };
            luil::text::text_format format {};
            const auto mark = [&](const std::u8string_view word, const luil::text::text_mark marks) {
                const std::size_t at { text.find(word) };
                format.runs.push_back({ at, at + word.size(), marks });
            };
            mark(u8"굵게", luil::text::text_mark::bold);
            mark(u8"기울임", luil::text::text_mark::italic);
            mark(u8"밑줄", luil::text::text_mark::underline);
            mark(u8"코드", luil::text::text_mark::code);
            const std::size_t link { text.find(u8"링크") };
            format.links.push_back({ link, link + std::u8string_view { u8"링크" }.size(), std::u8string { rich_text_link_address } });
            luil::text::text_edit_set_formatted_text(state_, text, std::make_shared<const luil::text::text_format>(std::move(format)));
            presenter_.update(state_);
        }

        // 이 칸의 편집 요청을 적용한다. 같은 logic turn에서 구간을 다시 옮긴다. 늦으면 칸이 한 frame 낡은 offset으로 그린다.
        void apply_edit(const luil::text_edit_request& request)
        {
            luil::apply_text_edit(state_, request);
            presenter_.update(state_);
        }

        // 서식 명령과 클립보드 답, 스크롤 메시지를 받는다. 받았으면 참이다.
        //  - 복사·잘라내기·붙여넣기는 클립보드 요청을 지어 쥐어 둔다. host를 쥔 셸이 이어서 `post_clipboard_request`를 부른다.
        bool handle(const luil::app_message& message)
        {
            if (const auto* const command { message.get<rich_text_command_intent>() }; command != nullptr)
            {
                if (clipboard_command(command->command))
                    return true;
                // 링크는 대화 상자 대신 고정 주소다. 켜져 있으면 걷는다.
                if (command->command == luil::rich_text_command::link)
                    static_cast<void>(luil::set_rich_text_link(state_, luil::rich_text_state_of(state_).link ? std::u8string_view {} : rich_text_link_address));
                else
                    static_cast<void>(luil::apply_rich_text_command(state_, command->command));
                presenter_.update(state_);
                return true;
            }
            if (const auto* const answer { message.get<rich_text_clipboard_intent>() }; answer != nullptr)
            {
                paste(answer->data);
                return true;
            }
            if (const auto* const scroll { message.get<rich_text_scroll_intent>() }; scroll != nullptr)
            {
                // 범위 다듬기는 칸이 한다. 아래로 넘친 값만 0으로 막는다.
                scroll_ = std::max(0.0f, scroll_ + scroll->delta);
                return true;
            }
            if (const auto* const scroll_to { message.get<rich_text_scroll_to_intent>() }; scroll_to != nullptr)
            {
                scroll_ = std::max(0.0f, scroll_to->offset);
                return true;
            }
            return false;
        }

        [[nodiscard]] const luil::text::text_edit_state& state() const noexcept
        {
            return state_;
        }

        // 쥐어 둔 클립보드 요청을 `post`로 host에 넣고, 받아들였는지에 맞춰 마무리한다. 쥔 것이 없으면 아무 일도 없다.
        //  - `post`는 `app_host::post_clipboard_request`의 답을 그대로 돌려준다. host가 없으면 거짓이다.
        //  - 거짓은 요청이 클립보드에 닿지 않는다는 뜻이다. 잘라낼 글을 지우지 않고 상태 글에 적는다. 지우면 글이 어디에도 남지 않는다.
        void post_clipboard_request(const std::function<bool(luil::clipboard_request)>& post)
        {
            std::optional<outgoing_request> outgoing { std::exchange(outgoing_, std::nullopt) };
            if (outgoing.has_value() == false)
                return;

            const bool accepted { post(std::move(outgoing->request)) };
            switch (outgoing->command)
            {
            case luil::rich_text_command::copy:
                clipboard_status_ = accepted ? u8"복사 · " + outgoing->summary : std::u8string { u8"복사하지 못함 · 클립보드 요청이 거절됨" };
                return;
            case luil::rich_text_command::cut:
                if (accepted == false)
                {
                    clipboard_status_ = u8"잘라내지 못함 · 글은 그대로 있음";
                    return;
                }
                // 요청을 지은 뒤 글이나 고른 곳이 바뀌었으면 복사만 한 셈이다. 엉뚱한 글을 지우지 않는다.
                if (outgoing->still_selects(state_) == false || luil::text::text_edit_erase_selection(state_) == false)
                {
                    clipboard_status_ = u8"복사 · " + outgoing->summary;
                    return;
                }
                presenter_.update(state_);
                clipboard_status_ = u8"잘라내기 · " + outgoing->summary;
                return;
            default:
                // 거절된 붙여넣기는 답이 오지 않는다. 먼저 넣은 붙여넣기의 답이 남아 있을 수 있어 그 답의 넣는 법은 두고 간다.
                if (accepted)
                    paste_plain_ = outgoing->command == luil::rich_text_command::paste_plain;
                else
                    clipboard_status_ = u8"붙여넣지 못함 · 클립보드 요청이 거절됨";
                return;
            }
        }

        // label `rich-clipboard`가 그리는 글이다. 마지막 복사·붙여넣기가 실은 HTML의 크기와 굵게 구간 수, 링크 수다.
        [[nodiscard]] const std::u8string& clipboard_text() const noexcept
        {
            return clipboard_status_;
        }

        // 서식 칸이다. 칸에 키 처리기를 달아 Ctrl+B·I·U·K를 서식 명령으로 바꾼다. 판정용 표는 정적이다.
        [[nodiscard]] std::unique_ptr<luil::text_area_element> make_editor(const luil::ui_element_kind kind, luil::text_input_view view) const
        {
            luil::text_area_config config {};
            config.placeholder = u8"서식 있는 글";
            config.scroll_offset = scroll_;
            config.scroll = [](const float delta) { return luil::make_app_action(rich_text_scroll_intent { delta }); };
            config.scroll_to = [](const float offset) { return luil::make_app_action(rich_text_scroll_to_intent { offset }); };
            config.wrap_cache = wrap_;
            config.spans = presenter_.spans();
            config.links = presenter_.links();
            // 복사·붙여넣기 키를 칸이 쓰지 않고 키 처리기로 넘겨 서식째 주고받는다. 넘기는 갈래가 controller에 들어오기 전에는
            // 칸이 지금처럼 평문으로 복사한다.
            config.clipboard_keys_to_parent = true;
            auto editor { std::make_unique<luil::text_area_element>(luil::ui_element_id { kind, u8"rich-editor" }, std::move(view), std::move(config)) };
            editor->set_key_handler(luil::make_rich_text_key_handler(luil::make_rich_text_commands({}),
                [](const luil::rich_text_command command) { return luil::make_app_action(rich_text_command_intent { command }); }));
            return editor;
        }

        // 서식 토글 다섯이다. 누르는 동안 초점이 칸에 남아 IME 조합이 끊기지 않는다 (`set_preserve_pointer_focus`).
        //  - `line_height`는 토글 줄 하나의 높이이고, 폭이 모자라면 토글이 다음 줄로 넘어간다.
        [[nodiscard]] std::unique_ptr<flow_row_element> make_toolbar(const luil::ui_element_kind layout_kind, const float spacing, const float line_height) const
        {
            const luil::rich_text_state on { luil::rich_text_state_of(state_) };
            auto row { std::make_unique<flow_row_element>(luil::ui_element_id { layout_kind, u8"rich-toolbar" }, spacing, line_height) };
            const auto add = [&row](std::u8string owner, std::u8string label, const bool checked, const luil::rich_text_command command) {
                luil::check_config toggle {};
                toggle.owner = std::move(owner);
                toggle.style = luil::check_style::toggle_button;
                toggle.label = std::move(label);
                toggle.checked = checked;
                toggle.toggle = luil::make_message_action(rich_text_command_intent { command });
                auto element { std::make_unique<luil::check_element>(std::move(toggle)) };
                element->set_preserve_pointer_focus(true);
                row->add(std::move(element));
            };
            add(u8"rich-bold", u8"굵게", on.bold, luil::rich_text_command::bold);
            add(u8"rich-italic", u8"기울임", on.italic, luil::rich_text_command::italic);
            add(u8"rich-underline", u8"밑줄", on.underline, luil::rich_text_command::underline);
            add(u8"rich-code", u8"코드", on.code, luil::rich_text_command::code);
            add(u8"rich-link", u8"링크", on.link, luil::rich_text_command::link);
            return row;
        }

        // 서식 복사와 붙여넣기 단추 줄이다. 칸의 Ctrl+C·Ctrl+V와 같은 메시지를 낸다. 누르는 동안 초점이 칸에 남는다.
        [[nodiscard]] std::unique_ptr<luil::stack_element> make_clipboard_buttons(const luil::ui_element_kind kind, const float spacing, const float button_width) const
        {
            luil::stack_config config {};
            config.direction = luil::stack_direction::row;
            config.spacing = spacing;
            auto row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind, u8"rich-clipboard-buttons" }, config) };
            const auto add = [&row, kind, button_width](std::u8string owner, std::u8string text, const luil::rich_text_command command) {
                auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind, std::move(owner) }, luil::text_button_config { .text = std::move(text) }) };
                button->set_action(luil::ui_trigger::left_click, luil::make_message_action(rich_text_command_intent { command }));
                button->set_preserve_pointer_focus(true);
                row->add(std::move(button), button_width);
            };
            add(u8"rich-copy", u8"서식 복사", luil::rich_text_command::copy);
            add(u8"rich-paste", u8"서식 붙여넣기", luil::rich_text_command::paste);
            return row;
        }

        // label `rich-state`가 그리는 글이다. 앞의 다섯은 지금 켜짐, 뒤의 셋은 서식 구간 수·링크 수·칸 기록의 되돌리기 수다.
        //  - 좁은 화면(모바일)은 한 줄 label에 다 들지 않아 두 조각(`marks_text`·`counts_text`)을 두 줄에 나눠 그린다.
        [[nodiscard]] std::u8string status_text() const
        {
            return marks_text() + u8" · " + counts_text();
        }

        // "굵게 켜짐 · 기울임 꺼짐 · 밑줄 꺼짐 · 코드 꺼짐 · 링크 꺼짐"
        [[nodiscard]] std::u8string marks_text() const
        {
            const luil::rich_text_state on { luil::rich_text_state_of(state_) };
            const auto word = [](const std::u8string_view name, const bool value) { return std::u8string { name } + (value ? u8" 켜짐" : u8" 꺼짐"); };
            return word(u8"굵게", on.bold) + u8" · " + word(u8"기울임", on.italic) + u8" · " + word(u8"밑줄", on.underline) + u8" · " + word(u8"코드", on.code)
                + u8" · " + word(u8"링크", on.link);
        }

        // "구간 4 · 링크 1 · 되돌리기 0"
        [[nodiscard]] std::u8string counts_text() const
        {
            const std::size_t runs { state_.format != nullptr ? state_.format->runs.size() : 0 };
            const std::size_t links { state_.format != nullptr ? state_.format->links.size() : 0 };
            return u8"구간 " + number(runs) + u8" · 링크 " + number(links) + u8" · 되돌리기 " + number(state_.undo.size());
        }

    private:
        // host에 넣을 요청과, 그 답을 받고 마무리할 일이다.
        struct outgoing_request
        {
            luil::clipboard_request request {};
            luil::rich_text_command command { luil::rich_text_command::copy };
            // 복사·잘라내기가 실은 HTML의 요약이다.
            std::u8string summary {};
            // 요청을 지은 때의 글과 고른 곳이다. 잘라내기가 이것과 같을 때만 지운다.
            std::uint64_t edit_revision { 0 };
            std::size_t caret { 0 };
            std::size_t anchor { 0 };

            [[nodiscard]] bool still_selects(const luil::text::text_edit_state& state) const noexcept
            {
                return state.edit_revision == edit_revision && state.caret == caret && state.anchor == anchor;
            }
        };

        [[nodiscard]] static std::u8string number(const std::size_t value)
        {
            const std::string text { std::to_string(value) };
            return { text.begin(), text.end() };
        }

        // "HTML 412바이트 · 굵게 2 · 링크 1". 굵게는 굵은 구간 수다. HTML을 거른 값을 세어 왕복을 함께 보인다.
        [[nodiscard]] static std::u8string html_summary(const std::u8string_view html)
        {
            const luil::rich_text_fragment fragment { luil::rich_text_from_html(html) };
            const auto is_bold = [](const luil::text::text_mark_run& run) { return luil::text::has_mark(run.marks, luil::text::text_mark::bold); };
            const auto bold { std::count_if(fragment.format.runs.begin(), fragment.format.runs.end(), is_bold) };
            return u8"HTML " + number(html.size()) + u8"바이트 · 굵게 " + number(static_cast<std::size_t>(bold)) + u8" · 링크 " + number(fragment.format.links.size());
        }

        // 복사·잘라내기·붙여넣기 명령이면 클립보드 요청을 쥐고 참이다. 아직 넣지 않은 앞의 요청은 버린다.
        //  - 복사는 고른 구간의 글과 HTML을 한 클립에 넣는 요청이다. 잘라내기는 host가 받은 뒤에 고른 구간을 지운다 (실행 취소 한 걸음).
        //  - 붙여넣기는 글과 HTML을 함께 읽는 요청이다. 답은 `rich_text_clipboard_intent`로 온다.
        bool clipboard_command(const luil::rich_text_command command)
        {
            switch (command)
            {
            case luil::rich_text_command::copy:
            case luil::rich_text_command::cut: {
                outgoing_.reset();
                luil::clipboard_data_copy_request request { luil::rich_text_copy_request(state_) };
                if (request.text.empty())
                {
                    clipboard_status_ = u8"복사할 글 없음";
                    return true;
                }
                std::u8string summary { html_summary(request.html) };
                outgoing_ = outgoing_request {
                    .request = luil::clipboard_request { std::move(request) },
                    .command = command,
                    .summary = std::move(summary),
                    .edit_revision = state_.edit_revision,
                    .caret = state_.caret,
                    .anchor = state_.anchor,
                };
                return true;
            }
            case luil::rich_text_command::paste:
            case luil::rich_text_command::paste_plain:
                outgoing_ = outgoing_request { .request = luil::clipboard_request { luil::clipboard_data_paste_request { rich_text_clipboard_tag } }, .command = command };
                return true;
            default:
                return false;
            }
        }

        void paste(const luil::clipboard_data& data)
        {
            if (luil::rich_text_paste(state_, data, paste_plain_) == false)
            {
                clipboard_status_ = u8"붙여넣을 글 없음";
                return;
            }
            presenter_.update(state_);
            const bool formatted { paste_plain_ == false && luil::rich_text_from_html(data.html).text.empty() == false };
            clipboard_status_ = formatted ? u8"붙여넣기 · " + html_summary(data.html) : std::u8string { u8"붙여넣기 · 글만" };
        }

        luil::text::text_edit_state state_ {};
        luil::rich_text_presenter presenter_ {};
        float scroll_ { 0.0f };
        std::shared_ptr<luil::text_area_wrap_cache> wrap_ { std::make_shared<luil::text_area_wrap_cache>() };
        // host에 넣을 클립보드 요청이다. 셸이 `post_clipboard_request`로 넣는다.
        std::optional<outgoing_request> outgoing_ {};
        // 붙여넣기 답을 서식 없이 넣는가 (Ctrl+Shift+V).
        bool paste_plain_ { false };
        std::u8string clipboard_status_ { u8"복사·붙여넣기 전" };
    };
}

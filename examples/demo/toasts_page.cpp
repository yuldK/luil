#include "demo/toasts_page.h"

#include "luil/generated/codicons.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/layer_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/teaching_tip_element.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

namespace demo {
    namespace {
        constexpr std::array<luil::ui_severity, 4> bar_severities { luil::ui_severity::info, luil::ui_severity::success, luil::ui_severity::warning, luil::ui_severity::error };
        // 다루기를 끝낸 토스트에 적어도 남겨 두는 시간이다. 흐려지는 시간(`luil::toast_fade`)보다 길어야 다시 또렷하게 선다.
        constexpr std::chrono::milliseconds toast_minimum_remaining { 1000 };

        // 막대마다의 글이다. owner는 막대와 상태 label의 키이고, 낱말은 label에 적히는 심각도 이름이다.
        struct bar_text
        {
            std::u8string_view owner {};
            std::u8string_view word {};
            std::u8string_view title {};
            std::u8string_view message {};
            std::u8string_view action {};
        };

        [[nodiscard]] bar_text bar_text_of(const luil::ui_severity severity) noexcept
        {
            switch (severity)
            {
            case luil::ui_severity::success:
                return { u8"success", u8"성공", u8"저장했다", u8"변경한 내용을 서버에 올렸다. 다른 기기에서도 곧 볼 수 있다.", u8"열기" };
            case luil::ui_severity::warning:
                return { u8"warning", u8"경고", u8"저장 공간이 얼마 남지 않았다", u8"남은 공간이 1GB 아래다. 오래된 파일을 정리하거나 저장 공간을 늘려야 한다.", u8"정리" };
            case luil::ui_severity::error:
                return { u8"error", u8"오류", u8"동기화하지 못했다", u8"서버에 닿지 않는다. 연결을 확인한 뒤 다시 시도한다.", u8"다시 시도" };
            case luil::ui_severity::info:
                break;
            }
            return { u8"info", u8"정보", u8"새 버전이 있다", u8"지금 설치하면 작업 중인 문서를 저장한 뒤 다시 연다. 설치하는 동안에는 앱을 쓸 수 없다.", u8"설치" };
        }

        [[nodiscard]] std::size_t bar_index(const luil::ui_severity severity) noexcept
        {
            return static_cast<std::size_t>(severity);
        }

        [[nodiscard]] std::u8string availability_text(const std::optional<luil::notification_availability>& availability)
        {
            if (availability.has_value() == false)
                return u8"확인 전";
            switch (*availability)
            {
            case luil::notification_availability::available:
                return u8"사용 가능";
            case luil::notification_availability::blocked:
                return u8"꺼짐";
            case luil::notification_availability::permission_needed:
                return u8"권한 필요";
            case luil::notification_availability::unsupported:
                break;
            }
            return u8"지원 안 함";
        }

        // 답의 갈래 이름은 API 값 그대로 적는다. 실패 글은 OS가 준 진단이라 뒤에 붙인다.
        [[nodiscard]] std::u8string permission_text(const std::optional<os_notification_permission_intent>& permission)
        {
            if (permission.has_value() == false)
                return u8"묻기 전";
            if (permission->pending)
                return u8"물었다 — 답을 기다린다";
            switch (permission->state)
            {
            case luil::permission_state::granted:
                return u8"허락됨";
            case luil::permission_state::denied:
                return u8"거절됨";
            case luil::permission_state::not_required:
                break;
            }
            return u8"묻지 않아도 된다";
        }

        [[nodiscard]] std::u8string result_text(const std::optional<luil::platform_result>& result)
        {
            if (result.has_value() == false)
                return u8"없음";
            std::u8string text {};
            switch (result->status)
            {
            case luil::platform_status::ok:
                return u8"ok";
            case luil::platform_status::not_found:
                text = u8"not_found";
                break;
            case luil::platform_status::unsupported:
                text = u8"unsupported";
                break;
            case luil::platform_status::failed:
                text = u8"failed";
                break;
            }
            if (result->error.empty() == false)
                text += u8" · " + result->error;
            return text;
        }

        [[nodiscard]] std::u8string event_text(const std::optional<luil::notification_event>& event)
        {
            if (event.has_value() == false)
                return u8"없음";
            std::u8string text {};
            switch (event->kind)
            {
            case luil::notification_event_kind::activated:
                text = u8"눌림 " + event->id;
                if (event->launched)
                    text += u8" · 꺼진 앱에서";
                break;
            case luil::notification_event_kind::dismissed:
                text = u8"닫음 " + event->id;
                break;
            case luil::notification_event_kind::failed:
                text = u8"실패 " + event->id + u8" · " + event->error;
                break;
            }
            if (event->lost_before > 0)
                text += u8" · 앞서 버린 사건 " + to_u8(static_cast<int>(event->lost_before)) + u8"개";
            return text;
        }

        // 풍선이 닫힌 계기의 낱말이다. 상태 label에 적힌다.
        [[nodiscard]] std::u8string_view dismiss_word(const luil::teaching_tip_dismiss_reason reason) noexcept
        {
            switch (reason)
            {
            case luil::teaching_tip_dismiss_reason::outside:
                return u8"바깥 누름";
            case luil::teaching_tip_dismiss_reason::escape:
                return u8"Esc";
            case luil::teaching_tip_dismiss_reason::back:
                return u8"뒤로 가기";
            case luil::teaching_tip_dismiss_reason::close_button:
                break;
            }
            return u8"닫기 단추";
        }

        [[nodiscard]] luil::info_bar_config make_info_bar(const luil::ui_severity severity)
        {
            const bar_text text { bar_text_of(severity) };
            luil::info_bar_config bar {};
            bar.owner = std::u8string { text.owner };
            bar.severity = severity;
            bar.title = std::u8string { text.title };
            bar.message = std::u8string { text.message };
            bar.action_label = std::u8string { text.action };
            bar.action = luil::make_message_action(info_bar_intent { severity, false });
            bar.close = luil::make_message_action(info_bar_intent { severity, true });
            return bar;
        }
    }

    bool toasts_page::handle(const luil::app_message& message)
    {
        if (const auto* const request { message.get<toast_request_intent>() }; request != nullptr)
        {
            push(*request);
            return true;
        }
        if (const auto* const scroll { message.get<toasts_scroll_intent>() }; scroll != nullptr)
        {
            scroll_ = std::max(0.0f, scroll_ + scroll->delta);
            return true;
        }
        if (const auto* const bar { message.get<info_bar_intent>() }; bar != nullptr)
        {
            const bar_text text { bar_text_of(bar->severity) };
            last_bar_action_ = std::u8string { text.word } + u8" 막대 " + std::u8string { bar->close ? std::u8string_view { u8"닫기" } : text.action };
            // 닫는 것은 막대가 아니라 앱이다. 다음 frame에 이 막대를 짓지 않는다.
            if (bar->close)
                bars_open_[bar_index(bar->severity)] = false;
            return true;
        }
        if (const auto* const status { message.get<os_notification_status_intent>() }; status != nullptr)
        {
            os_status_ = status->availability;
            return true;
        }
        if (const auto* const result { message.get<os_notification_result_intent>() }; result != nullptr)
        {
            os_result_ = result->result;
            return true;
        }
        if (const auto* const event { message.get<os_notification_event_intent>() }; event != nullptr)
        {
            os_event_ = event->event;
            return true;
        }
        if (const auto* const permission { message.get<os_notification_permission_intent>() }; permission != nullptr)
        {
            os_permission_ = *permission;
            return true;
        }
        if (const auto* const open { message.get<tip_open_intent>() }; open != nullptr)
        {
            tip_open_ = true;
            tip_modal_ = open->modal;
            tip_opener_ = open->opener;
            tip_opened_at_ = std::chrono::steady_clock::now();
            // 명령으로 연 비modal 풍선은 초점을 primary로 옮긴다. 덮개는 가둠의 진입이 옮긴다.
            if (tip_modal_ == false)
                request_focus(luil::teaching_tip_element::primary_id(tip_owner));
            return true;
        }
        if (const auto* const dismiss { message.get<tip_dismiss_intent>() }; dismiss != nullptr)
        {
            finish_tip(std::u8string { dismiss_word(dismiss->reason) });
            return true;
        }
        if (const auto* const action { message.get<tip_action_intent>() }; action != nullptr)
        {
            // 행동 단추는 풍선을 닫지 않는다. 닫는 것은 이 앱의 선택이다.
            finish_tip(action->primary ? u8"써 보기" : u8"나중에");
            return true;
        }
        if (message.get<tip_target_intent>() != nullptr)
        {
            push({ .text = u8"새 기능을 눌렀다." });
            return true;
        }
        if (message.get<info_bar_reopen_intent>() != nullptr)
        {
            bars_open_.fill(true);
            last_bar_action_ = u8"막대 다시 열기";
            return true;
        }
        if (const auto* const undo { message.get<toast_undo_intent>() }; undo != nullptr)
        {
            remove(undo->id);
            return true;
        }
        if (const auto* const close { message.get<toast_close_intent>() }; close != nullptr)
        {
            remove(close->id);
            return true;
        }
        if (const auto* const attention { message.get<toast_attention_intent>() }; attention != nullptr)
        {
            attend(attention->id, attention->attended);
            return true;
        }
        return false;
    }

    void toasts_page::push(const toast_request_intent& request)
    {
        prune();
        toast_entry entry {};
        entry.id = u8"toast-" + to_u8(++next_id_);
        entry.text = request.text;
        entry.severity = request.severity;
        entry.shown_at = std::chrono::steady_clock::now();
        entry.duration = request.duration;
        entry.undoable = request.undoable || request.duration.count() == 0;
        toasts_.push_back(std::move(entry));
    }

    void toasts_page::remove(const std::u8string_view id)
    {
        std::erase_if(toasts_, [id](const toast_entry& entry) { return entry.id == id; });
    }

    void toasts_page::attend(const std::u8string_view id, const bool attended)
    {
        // 지운 토스트의 끝 알림은 흘려보낸다.
        const auto found { std::find_if(toasts_.begin(), toasts_.end(), [id](const toast_entry& entry) { return entry.id == id; }) };
        if (found == toasts_.end())
            return;
        const std::chrono::steady_clock::time_point now { std::chrono::steady_clock::now() };
        if (attended)
        {
            if (found->paused_at.has_value() == false)
                found->paused_at = now;
            return;
        }
        if (found->paused_at.has_value())
        {
            found->shown_at += now - *found->paused_at;
            found->paused_at.reset();
            // 거의 다 지난 때에 멈춘 토스트가 떠나자마자 사라지지 않게 남은 시간의 바닥을 둔다. 보여 줄 시간보다 길게 주지는 않는다.
            if (found->duration.count() > 0)
                found->shown_at = std::max<std::chrono::steady_clock::time_point>(found->shown_at
                    , now + std::min(found->duration, toast_minimum_remaining) - found->duration
                );
        }
    }

    void toasts_page::prune()
    {
        // 만료된 토스트를 지운다.
        // 만료 시각은 next_expiry가 driver의 next_tick으로 예고하므로
        // 메시지가 없어도 그 시각의 tick이 이 함수를 불러 목록이 실제로 준다.
        const std::chrono::steady_clock::time_point now { std::chrono::steady_clock::now() };
        std::erase_if(toasts_, [now](const toast_entry& entry) { return entry.paused_at.has_value() == false && entry.duration.count() > 0 && now >= entry.shown_at + entry.duration; });
    }

    std::optional<std::chrono::steady_clock::time_point> toasts_page::next_expiry() const
    {
        // 풍선 상태 label이 이번 frame의 대상 자리와 다르면 지금 한 frame을 더 짓는다.
        if (tip_relabel_)
            return std::chrono::steady_clock::now();
        std::optional<std::chrono::steady_clock::time_point> next {};
        for (const toast_entry& entry : toasts_)
        {
            if (entry.duration.count() == 0 || entry.paused_at.has_value())
                continue;
            const std::chrono::steady_clock::time_point at { entry.shown_at + entry.duration };
            if (next.has_value() == false || at < *next)
                next = at;
        }
        return next;
    }

    std::unique_ptr<luil::ui_element> toasts_page::build(const float width, const float height, const float scale)
    {
        static_cast<void>(height);
        page_root_ = nullptr;
        page_layout page { u8"toasts", width, scale };
        page.heading(std::u8string { navigation_label(page_toasts) }, u8"토스트는 오른쪽 아래에 쌓이고, 시간이 다 되면 흐려진다.");
        add_tip_card(page);

        // 심각도별 트리거다. 단추의 글리프가 토스트에 붙을 글리프와 같다.
        page.begin_card(u8"심각도", u8"바탕은 모두 같은 중립 색이다. 심각도는 아이콘과 그 색이 말한다.");
        luil::stack_config row_config {};
        row_config.direction = luil::stack_direction::row;
        row_config.spacing = 8.0f;
        auto row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"toast-triggers" }, row_config) };
        const auto add_trigger = [&row](std::u8string owner, std::u8string label, const char32_t glyph, const luil::toast_severity severity) {
            luil::text_button_config config {};
            config.text = std::move(label);
            config.glyph = glyph;
            auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_toast_trigger, std::move(owner) }, std::move(config)) };
            button->set_cursor(luil::ui_cursor::hand);
            button->set_action(luil::ui_trigger::left_click, [severity](const luil::ui_action_context&) -> std::vector<luil::input_action> {
                std::u8string text {};
                switch (severity)
                {
                case luil::toast_severity::success:
                    text = u8"저장했다.";
                    break;
                case luil::toast_severity::warning:
                    text = u8"저장 공간이 얼마 남지 않았다.";
                    break;
                case luil::toast_severity::error:
                    text = u8"저장하지 못했다.";
                    break;
                case luil::toast_severity::info:
                    text = u8"새 버전이 있다.";
                    break;
                }
                return { luil::make_app_action(toast_request_intent { std::move(text), severity }) };
            });
            row->add_fit(std::move(button));
        };
        add_trigger(u8"info", u8"정보", luil::codicons::icon_info, luil::toast_severity::info);
        add_trigger(u8"success", u8"성공", luil::codicons::icon_pass, luil::toast_severity::success);
        add_trigger(u8"warning", u8"경고", luil::codicons::icon_warning, luil::toast_severity::warning);
        add_trigger(u8"error", u8"오류", luil::codicons::icon_error, luil::toast_severity::error);
        page.add(std::move(row), button_row_height(app_metrics()));
        page.end_card();

        // "실행 취소"가 있는 토스트다. 계속 남는 것(duration 0)의 단추는 Tab 자리고, 사라지는 것의 단추에는 명령으로 들어간다.
        page.begin_card(u8"실행 취소 토스트", u8"남는 토스트의 단추에는 Tab이 닿고, 사라지는 토스트에는 F8로 들어가 Esc로 돌아온다. 다루는 동안에는 사라지지 않는다.");
        luil::stack_config undo_row_config {};
        undo_row_config.direction = luil::stack_direction::row;
        undo_row_config.spacing = 8.0f;
        auto undo_row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"toast-sticky-row" }, undo_row_config) };
        const auto add_undo = [&undo_row](std::u8string owner, std::u8string label, luil::ui_action action) {
            auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_toast_trigger, std::move(owner) }, luil::text_button_config { .text = std::move(label) }) };
            button->set_cursor(luil::ui_cursor::hand);
            button->set_action(luil::ui_trigger::left_click, std::move(action));
            undo_row->add_fit(std::move(button));
        };
        add_undo(u8"sticky", u8"남는 토스트", luil::make_message_action(toast_request_intent { u8"항목을 지웠다.", luil::toast_severity::info, std::chrono::milliseconds { 0 } }));
        add_undo(u8"expiring", u8"사라지는 토스트", luil::make_message_action(toast_request_intent { u8"항목을 옮겼다.", luil::toast_severity::info, std::chrono::milliseconds { 6000 }, true }));
        add_undo(u8"focus-toasts", u8"토스트로 초점 옮기기", [](const luil::ui_action_context&) -> std::vector<luil::input_action> {
            return { luil::input_action { luil::ui_command::focus_toasts } };
        });
        page.add(std::move(undo_row), button_row_height(app_metrics()));
        page.end_card();

        // 정보 막대다. 토스트와 달리 닫기 전까지 남고, 본문은 폭에서 줄을 바꾼다.
        // 높이가 폭에 달려 있어 맞춤 항목으로 담는다. 페이지 높이를 세려고 같은 폭에서 한 번 잰다.
        page.begin_card(u8"정보 막대", u8"닫기 전까지 남는다. 본문은 폭에서 줄을 바꾸고, 글 폭이 좁으면 동작 단추가 글 아래로 내려간다.");
        const float bar_width { page_layout::card_content_width(width) };
        for (const luil::ui_severity severity : bar_severities)
        {
            if (bars_open_[bar_index(severity)] == false)
                continue;
            luil::info_bar_config bar { make_info_bar(severity) };
            const float bar_height { luil::info_bar_element::measure(bar, luil::measure_context { .scale = scale, .style = app_style() }, bar_width).height };
            page.add(std::make_unique<luil::info_bar_element>(std::move(bar)), luil::stack_item { .length = bar_height, .fit = true });
            page.gap(8.0f);
        }
        // 열림과 마지막 동작은 label로도 그려 보조 기술과 자동화가 되읽는다.
        bool any_closed { false };
        for (const luil::ui_severity severity : bar_severities)
        {
            const bar_text text { bar_text_of(severity) };
            const bool open { bars_open_[bar_index(severity)] };
            any_closed = any_closed || open == false;
            page.add_fit(make_sentence({ kind_text, u8"info-bar-state-" + std::u8string { text.owner } }, std::u8string { text.word } + u8" 막대: " + (open ? u8"열림" : u8"닫힘"), 12.0f, luil::label_color_role::dim, 22.0f));
        }
        page.add_fit(make_sentence({ kind_text, u8"info-bar-last-action" }, std::u8string { u8"마지막 동작: " } + (last_bar_action_.empty() ? std::u8string { u8"없음" } : last_bar_action_), 12.0f, luil::label_color_role::dim, 22.0f));
        if (any_closed)
        {
            // 닫은 막대는 tree에 없다. 다시 열 길은 앱이 따로 둔다.
            auto reopen { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_toast_trigger, u8"info-bar-reopen" }, luil::text_button_config { .text = u8"막대 다시 열기" }) };
            reopen->set_cursor(luil::ui_cursor::hand);
            reopen->set_action(luil::ui_trigger::left_click, luil::make_message_action(info_bar_reopen_intent {}));
            luil::stack_config reopen_row_config {};
            reopen_row_config.direction = luil::stack_direction::row;
            auto reopen_row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"info-bar-reopen-row" }, reopen_row_config) };
            reopen_row->add_fit(std::move(reopen));
            page.gap(8.0f);
            page.add(std::move(reopen_row), button_row_height(app_metrics()));
        }
        page.end_card();

        add_os_notification_card(page);
        auto root { page.finish(scroll_, [](const float delta) { return luil::make_app_action(toasts_scroll_intent { delta }); }) };
        page_root_ = root.get();
        return root;
    }

    void toasts_page::add_tip_card(page_layout& page)
    {
        page.begin_card(u8"안내 풍선", u8"새 기능 단추를 꼬리로 가리킨다. 덮개는 바깥 누름과 Esc로도 닫히고, 비모달은 닫기 단추로만 닫힌다.");
        luil::stack_config row_config {};
        row_config.direction = luil::stack_direction::row;
        row_config.spacing = 8.0f;
        auto row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"tip-buttons" }, row_config) };
        auto target { std::make_unique<luil::text_button_element>(tip_target_id(), luil::text_button_config { .text = u8"새 기능" }) };
        target->set_cursor(luil::ui_cursor::hand);
        target->set_action(luil::ui_trigger::left_click, luil::make_message_action(tip_target_intent {}));
        row->add_fit(std::move(target));
        const auto add_opener = [&row](std::u8string owner, std::u8string label, const bool modal) {
            auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_toast_trigger, std::move(owner) }, luil::text_button_config { .text = std::move(label) }) };
            button->set_cursor(luil::ui_cursor::hand);
            // 연 단추가 돌아갈 자리다. 액션이 자기 id를 받는다.
            button->set_action(luil::ui_trigger::left_click, [modal](const luil::ui_action_context& context) -> std::vector<luil::input_action> {
                return { luil::make_app_action(tip_open_intent { modal, context.element }) };
            });
            row->add_fit(std::move(button));
        };
        add_opener(u8"toasts/tip-open-modal", u8"덮개로 열기", true);
        add_opener(u8"toasts/tip-open-modeless", u8"비모달로 열기", false);
        page.add(std::move(row), button_row_height(app_metrics()));
        page.gap(8.0f);

        // 열림, 방향, 마지막 닫힘을 label로 그려 UIA가 되읽는다. 방향은 바라는 방향이고, 지난 frame에 대상을 찾지 못했으면 "대상 없음"이다.
        std::u8string state { u8"안내 풍선: " };
        if (tip_open_)
            state += tip_modal_ ? u8"열림(덮개)" : u8"열림(비모달)";
        else
            state += u8"닫힘";
        state += u8" · 방향: ";
        if (tip_open_ == false)
            state += u8"없음";
        else
            state += tip_target_found_ ? u8"아래" : u8"대상 없음";
        state += u8" · 마지막 닫힘: ";
        state += tip_last_close_.empty() ? std::u8string { u8"없음" } : tip_last_close_;
        tip_label_found_ = tip_target_found_;
        page.add_fit(make_sentence({ kind_text, u8"toasts/tip-state" }, std::move(state), 12.0f, luil::label_color_role::dim, 22.0f));
        page.end_card();
    }

    void toasts_page::finish_tip(std::u8string reason)
    {
        // 늦게 온 닫기 메시지가 다시 연 풍선의 기록을 덮지 않는다.
        if (tip_open_ == false)
            return;
        tip_open_ = false;
        tip_last_close_ = std::move(reason);
        // 비modal은 가둠이 없어 되돌리기가 없다. 연 단추로 초점 요청을 싣는다.
        if (tip_modal_ == false && tip_opener_ != luil::ui_element_id {})
            request_focus(tip_opener_);
    }

    void toasts_page::close_tip()
    {
        tip_open_ = false;
        tip_relabel_ = false;
    }

    bool toasts_page::tip_open() const noexcept
    {
        return tip_open_;
    }

    void toasts_page::request_focus(luil::ui_element_id target)
    {
        ++focus_revision_;
        focus_target_ = std::move(target);
    }

    std::optional<luil::focus_request> toasts_page::make_focus_request() const
    {
        if (focus_revision_ == 0)
            return std::nullopt;
        return luil::focus_request { .id = focus_revision_, .target = focus_target_ };
    }

    void toasts_page::add_os_notification_card(page_layout& page) const
    {
        page.begin_card(u8"OS 알림", u8"앱 창 밖 OS 알림 센터에 올린다. 알림을 누르면 데모가 앞으로 오고 사건 줄이 바뀐다.");
        luil::stack_config row_config {};
        row_config.direction = luil::stack_direction::row;
        row_config.spacing = 8.0f;
        auto row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"os-notification-buttons" }, row_config) };
        const auto add_button = [&row](std::u8string owner, std::u8string label, const os_notification_action action) {
            auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_toast_trigger, std::move(owner) }, luil::text_button_config { .text = std::move(label) }) };
            button->set_cursor(luil::ui_cursor::hand);
            button->set_action(luil::ui_trigger::left_click, luil::make_message_action(os_notification_request_intent { action }));
            row->add_fit(std::move(button));
        };
        add_button(u8"os-notification-send", u8"OS 알림 보내기", os_notification_action::send);
        add_button(u8"os-notification-replace", u8"OS 알림 바꾸기", os_notification_action::replace);
        add_button(u8"os-notification-close", u8"OS 알림 거두기", os_notification_action::close);
        add_button(u8"os-notification-permission", u8"알림 권한 묻기", os_notification_action::request_permission);
        page.add(std::move(row), button_row_height(app_metrics()));
        page.gap(8.0f);
        page.add_fit(make_sentence({ kind_text, u8"os-notification-status" }, u8"OS 알림 상태: " + availability_text(os_status_), 12.0f, luil::label_color_role::dim, 22.0f));
        page.add_fit(make_sentence({ kind_text, u8"os-notification-result" }, u8"OS 알림 결과: " + result_text(os_result_), 12.0f, luil::label_color_role::dim, 22.0f));
        page.add_fit(make_sentence({ kind_text, u8"os-notification-event" }, u8"OS 알림 사건: " + event_text(os_event_), 12.0f, luil::label_color_role::dim, 22.0f));
        page.add_fit(make_sentence({ kind_text, u8"os-notification-permission" }, u8"OS 알림 권한: " + permission_text(os_permission_), 12.0f, luil::label_color_role::dim, 22.0f));
#ifdef _WIN32
        // 데모는 시작할 때마다 앱 식별 `luil.Demo`를 HKCU에 쓴다. 지우는 길을 함께 적는다.
        page.add_fit(make_sentence({ kind_text, u8"os-notification-hint" }, u8"앱 식별 luil.Demo를 HKCU에 쓴다. 지우려면 luil_demo.exe --unregister-app-identity로 띄운다.", 11.0f, luil::label_color_role::dim, 22.0f));
#else
        // macOS는 앱 번들에서만 알림 센터가 서고, 처음 한 번 권한을 묻는다.
        page.add_fit(make_sentence({ kind_text, u8"os-notification-hint" }, u8"앱 번들(luil_demo.app)에서만 올라간다. 보내기 전에 알림 권한을 한 번 묻는다.", 11.0f, luil::label_color_role::dim, 22.0f));
#endif
        page.end_card();
    }

    std::unique_ptr<luil::ui_element> toasts_page::make_overlay()
    {
        prune();
        std::unique_ptr<luil::ui_element> tip { make_tip() };
        std::unique_ptr<luil::ui_element> stack { make_toast_stack() };
        if (tip == nullptr)
            return stack;
        if (stack == nullptr)
            return tip;
        // 둘 다 창 전체를 받는다. 풍선이 뒤라 위에 그려지고 Tab 순서의 끝이다.
        auto layer { std::make_unique<luil::layer_element>(luil::ui_element_id { kind_layout, u8"toasts/overlay" }) };
        layer->add(std::move(stack));
        layer->add(std::move(tip));
        return layer;
    }

    std::unique_ptr<luil::ui_element> toasts_page::make_tip()
    {
        // 이번 build의 가지가 있을 때만 대상을 찾는다. 쓴 뒤 잊어 다음 frame에 낡은 가지를 읽지 않는다.
        const luil::ui_element* const branch { page_root_ };
        page_root_ = nullptr;
        if (tip_open_ == false)
        {
            tip_relabel_ = false;
            return nullptr;
        }
        luil::teaching_tip_config config {};
        config.owner = std::u8string { tip_owner };
        if (branch != nullptr)
            config.target = luil::teaching_tip_target(*branch, tip_target_id());
        tip_target_found_ = config.target.has_value();
        tip_relabel_ = branch != nullptr && tip_target_found_ != tip_label_found_;
        config.side = luil::field_popup_side::below;
        config.modal = tip_modal_;
        config.title = u8"새 기능";
        config.body = u8"새 기능 단추로 바로 시작할 수 있다. 덮개 풍선은 바깥을 누르거나 Esc를 치면 닫힌다.";
        config.primary = luil::teaching_tip_button { u8"써 보기", luil::make_message_action(tip_action_intent { true }) };
        config.secondary = luil::teaching_tip_button { u8"나중에", luil::make_message_action(tip_action_intent { false }) };
        config.dismiss = [](const luil::teaching_tip_dismiss_reason reason) { return luil::make_app_action(tip_dismiss_intent { reason }); };
        config.focus_return = tip_opener_;
        config.opened_at = tip_opened_at_;
        return std::make_unique<luil::teaching_tip_element>(std::move(config));
    }

    std::unique_ptr<luil::ui_element> toasts_page::make_toast_stack() const
    {
        if (toasts_.empty())
            return nullptr;

        luil::toast_stack_config config {};
        config.owner = u8"toasts";
        config.corner = luil::toast_corner::bottom_right;
        config.maximum_count = 4;
        std::vector<luil::toast_config> toasts {};
        for (const toast_entry& entry : toasts_)
        {
            luil::toast_config toast {};
            toast.id = entry.id;
            toast.text = entry.text;
            toast.severity = entry.severity;
            toast.shown_at = entry.shown_at;
            toast.duration = entry.duration;
            toast.paused = entry.paused_at.has_value();
            const std::u8string id { entry.id };
            toast.dismiss = luil::make_message_action(toast_close_intent { id });
            toast.attention = [id](const bool attended) { return luil::make_app_action(toast_attention_intent { id, attended }); };
            // 만료 뒤의 누름은 라이브러리가 버리므로 사라지는 토스트에도 단추를 단다.
            if (entry.undoable)
            {
                toast.action_label = u8"실행 취소";
                toast.action = [id](const luil::ui_action_context&) -> std::vector<luil::input_action> {
                    return {
                        luil::make_app_action(toast_undo_intent { id }),
                        luil::make_app_action(toast_request_intent { u8"되돌렸다.", luil::toast_severity::success }),
                    };
                };
            }
            toasts.push_back(std::move(toast));
        }
        return std::make_unique<luil::toast_stack_element>(std::move(config), std::move(toasts));
    }
}

#include "mobile_demo/app.h"

#include "demo/readonly_undo_keys.h"
#include "luil/generated/codicons.h"
#include "luil/text/string_table.h"
#include "luil/ui/app_bar_element.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/message_box.h"
#include "luil/ui/page_transition_element.h"
#include "luil/ui/scroll_view_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/ui_platform.h"
#include "mobile_demo/page_list.h"

#include <algorithm>
#include <utility>

namespace mobile_demo {
    namespace {
        // 넓은 화면에서 왼쪽 목록의 폭이다.
        constexpr float navigation_width { 260.0f };
    }

    mobile_driver::mobile_driver()
    {
        // 라이브러리 언어는 프로세스에 남고 이 driver는 Activity마다 새로 선다. 시스템 칸이면 `on_started`가 다시 읽은 OS 목록을 따른다.
        if (luil::text_languages().has_value())
            text_language_ = device_.language();
    }

#if defined(__APPLE__)
    bool mobile_driver::handle_save(const luil::app_message& message)
    {
        const auto* const menu { message.get<field_menu_select_intent>() };
        if (message.get<split_invoke_intent>() != nullptr || (menu != nullptr && menu->owner == u8"save"))
        {
            if (page_ == page_popups && save_.start(menu != nullptr && menu->key == u8"save-as"))
            {
                popups_.close_popups();
                popups_.set_save_status(u8"저장할 폴더를 골라 주세요.");
            }
            return true;
        }
        const auto publish = [this](const std::u8string& path, const bool replace) {
            return publish_sample(path, popups_.sample_document(), replace);
        };
        std::optional<save_outcome> outcome {};
        if (const auto* result { message.get<luil::file_dialog_result>() }; result != nullptr)
            outcome = save_.selected(*result, publish);
        else if (const auto* answer { message.get<confirm_save>() }; answer != nullptr)
            outcome = save_.confirm(*answer, publish);
        else
            return false;
        if (outcome.has_value())
        {
            switch (*outcome)
            {
            case save_outcome::saved:
                popups_.set_save_status(u8"텍스트 파일을 저장했다.");
                break;
            case save_outcome::exists:
                popups_.set_save_status(u8"기존 파일 교체 확인 중");
                break;
            case save_outcome::failed:
                popups_.set_save_status(u8"저장하지 못했다. 파일 이름과 폴더 권한을 확인한다.");
                break;
            case save_outcome::cancelled:
                popups_.set_save_status(u8"저장을 취소했다.");
                break;
            }
        }
        return true;
    }
#endif

    void mobile_driver::handle(luil::app_message message)
    {
#if defined(__APPLE__)
        if (handle_save(message))
            return;
        if (message.get<close_intent>() != nullptr || message.get<back_intent>() != nullptr || message.get<navigate_intent>() != nullptr)
            save_.cancel();
#endif
        if (message.get<close_intent>() != nullptr)
        {
            closed_.store(true);
            return;
        }
        if (const auto* const metrics { message.get<window_metrics_intent>() }; metrics != nullptr)
        {
            // 전환은 움직임 줄이기가 켜지거나 창 크기·배율·폭 등급이 바뀌면(회전·화면 분할) 놓는다 (page-transition-design.md 결정 5).
            if ((metrics->reduce_motion && metrics_.reduce_motion == false) || metrics->width != metrics_.width || metrics->height != metrics_.height
                || metrics->scale != metrics_.scale || metrics->width_class != metrics_.width_class)
                page_motion_ = {};
            metrics_ = *metrics;
            // 시트 페이지는 metrics 메시지를 보지 못하므로 셸이 움직임 줄이기만 넘긴다.
            sheets_.set_reduce_motion(metrics->reduce_motion);
            return;
        }
        if (const auto* const clipboard_host { message.get<clipboard_host_intent>() }; clipboard_host != nullptr)
        {
            host_ = clipboard_host->host;
            return;
        }
        if (const auto* const navigate { message.get<navigate_intent>() }; navigate != nullptr)
        {
            // 떠나는 본문은 `page_`가 아직 옛 값일 때 짓는다. 목록에서 페이지로 들어가는 것은 앞으로다.
            //  - 안내 풍선은 대상이 있는 페이지에만 선다. 떠나는 본문을 짓기 전에 닫아 그 본문의 설명도 닫힘을 그린다.
            if (navigate->page != page_)
            {
                toasts_.close_tip();
                page_motion_ = make_page_motion(navigate->page, luil::page_transition_direction::forward);
            }
            page_ = navigate->page;
            // 페이지를 떠나면 그 페이지의 popup도 닫는다.
            close_popups();
            return;
        }
        if (message.get<back_intent>() != nullptr)
        {
            // 앱 바의 뒤로 단추와 시스템 뒤로 가기는 뒤로다.
            if (page_.empty() == false)
            {
                toasts_.close_tip();
                page_motion_ = make_page_motion({}, luil::page_transition_direction::backward);
            }
            page_.clear();
            close_popups();
            return;
        }
        if (const auto* const scroll { message.get<scroll_intent>() }; scroll != nullptr)
        {
            scrolls_[scroll->owner] += scroll->delta;
            return;
        }
        if (message.get<popup_close_intent>() != nullptr)
        {
            close_popups();
            return;
        }
        // 컨텍스트 메뉴 선택은 페이지가 메뉴를 닫고 셸이 토스트로 잇는다.
        if (const auto* const select { message.get<card_menu_select_intent>() }; select != nullptr)
        {
            static_cast<void>(popups_.handle(message));
            static_cast<void>(toasts_.handle(luil::app_message { toast_request_intent { u8"메뉴: " + select->key, luil::toast_severity::success } }));
            return;
        }
        // 페이지들의 메시지다. 타입이 겹치지 않아 처음 받는 쪽이 임자다. 편집 메시지만 타입이 같고
        // target으로 나뉜다 — 남의 target이면 handle이 거짓을 돌려준다.
        // 기본 페이지의 서식 칸이 쥔 클립보드 요청은 받은 자리에서 host에 넣는다.
        if (basics_.handle(message))
        {
            if (std::optional<luil::clipboard_request> request { basics_.take_clipboard_request() }; request.has_value() && host_ != nullptr)
                host_->post_clipboard_request(std::move(*request));
            return;
        }
        // OS 값과 언어 고르기는 페이지에도 간다. 언어를 라이브러리에 잇는 일만 셸이 한다. 페이지와 그 test는 전역 언어를 건드리지 않는다.
        if (const auto* const locale { message.get<device_locale_intent>() }; locale != nullptr)
        {
            system_languages_ = locale->languages;
            // "시스템"을 고른 뒤 OS 언어가 바뀌면 새 목록을 따른다. Android는 Activity가 다시 서서 새 driver가 여기로 온다.
            if (text_language_ == u8"system")
                apply_text_language(text_language_);
        }
        if (const auto* const language { message.get<device_language_intent>() }; language != nullptr)
            apply_text_language(language->value);
        if (lists_.handle(message) || tabs_.handle(message) || groups_.handle(message) || toasts_.handle(message) || popups_.handle(message) || zoom_.handle(message) || ink_.handle(message)
            || inspector_.handle(message) || theme_.handle(message) || device_.handle(message) || sheets_.handle(message) || smb_.handle(message)
            || files_.handle(message))
            return;
    }

    void mobile_driver::apply_text_language(const std::u8string& choice)
    {
        text_language_ = choice;
        if (choice == u8"system")
        {
            luil::set_text_languages(system_languages_);
            return;
        }
        const std::vector<std::u8string> languages { choice };
        luil::set_text_languages(languages);
    }

    void mobile_driver::stop_workers()
    {
#if defined(__APPLE__)
        save_.cancel();
#endif
        smb_.stop();
        files_.stop();
    }

    void mobile_driver::close_popups()
    {
        tabs_.close_popups();
        popups_.close_popups();
    }

    luil::page_transition mobile_driver::make_page_motion(const std::u8string& next, const luil::page_transition_direction direction)
    {
        page_motion_pending_ = false;
        if (device_.page_transition_enabled() == false || metrics_.reduce_motion || motion_slot_.width <= 0.0f || motion_slot_.height <= 0.0f)
            return {};
        const bool wide { metrics_.width_class != luil::window_width_class::compact };
        // 지난 frame과 꼴이 다르면(회전 직후) 자리가 맞지 않아 짓지 않는다.
        if (wide != motion_wide_)
            return {};
        // 넓은 화면의 오른쪽 판은 비어 있으면 첫 페이지를 보인다. 같은 페이지로 가는 것이면 바뀌는 것이 없다.
        const std::u8string shown { page_.empty() && wide ? std::u8string { page_basics } : page_ };
        const std::u8string coming { next.empty() && wide ? std::u8string { page_basics } : next };
        if (shown == coming)
            return {};
        const float scale { motion_scale_ };
        auto prior { make_body_page(shown, wide, motion_slot_.width / scale, motion_slot_.height / scale, scale) };
        auto tree { std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(prior), motion_slot_, scale, {}, theme_.style())) };
        // 좁은 화면은 목록 → 페이지를 가로로 민다. 넓은 화면의 오른쪽 판은 자리가 그대로라 옅어짐이다.
        luil::page_transition_style style {};
        style.effect = wide ? luil::page_transition_effect::fade : luil::page_transition_effect::slide;
        style.axis = luil::page_transition_axis::horizontal;
        style.direction = direction;
        // 시작 시각은 다음 frame이 들어오는 본문을 지은 뒤 다시 적는다 (`page_motion_pending_`).
        page_motion_pending_ = true;
        return luil::start_page_transition(std::move(tree), style, std::chrono::steady_clock::now(), metrics_.reduce_motion);
    }

    std::unique_ptr<luil::ui_element> mobile_driver::make_body_page(const std::u8string& page, const bool wide, const float width, const float height, const float scale)
    {
        if (wide == false && page.empty())
            return make_navigation(width, height, scale, false);
        return make_page(page, width, height, scale);
    }

    std::shared_ptr<const luil::ui_frame> mobile_driver::make_frame()
    {
        // 이 frame을 지은 시각이다. 놓은 뒤 도는 시트의 지금 값과 다음 예고(`next_tick`)가 같은 시각에서 센다.
        frame_time_ = std::chrono::steady_clock::now();
        const float scale { metrics_.scale > 0.0f ? metrics_.scale : 1.0f };
        const float width { metrics_.width > 0.0f ? metrics_.width : 480.0f };
        const float height { metrics_.height > 0.0f ? metrics_.height : 800.0f };
        // 폭 등급이 compact를 넘으면(600dp부터) 목록과 페이지를 나란히 둔다. 기기 방향이 아니라 창 폭으로 고르므로
        // 휴대폰 가로·화면 분할·접는 기기·태블릿이 한 규칙이다.
        const bool wide { metrics_.width_class != luil::window_width_class::compact };
        // 좁은 화면에서 페이지를 열었으면 뒤로 갈 자리가 있다.
        const bool nested { wide == false && page_.empty() == false };
        const std::u8string shown { page_.empty() && wide ? std::u8string { page_basics } : page_ };

        auto root { std::make_unique<luil::root_element>() };
        // 테마 페이지가 고른 스타일이다. 화면과 덮개를 이 스타일로 배치하고 tree와 popup에 싣는다.
        const std::shared_ptr<const luil::ui_style> app_style { theme_.style() };
        const luil::ui_style* const style { app_style.get() };
        root->arrange({ .slot = { 0.0f, 0.0f, width, height }, .scale = scale, .style = style });

        // 데스크톱 창으로 띄우면 창 caption이 맨 위에 선다. 앱 바는 그 아래에서 같은 일을 한다.
        float top { 0.0f };
        if (luil::current_ui_platform().window_caption)
        {
            luil::caption_config caption {};
            caption.title = u8"luil mobile demo";
            caption.minimize_tooltip = u8"최소화";
            caption.maximize_tooltip = u8"최대화 / 복원";
            caption.close_tooltip = u8"닫기";
            const float caption_height { luil::caption_element::height_for(caption) * scale };
            auto element { std::make_unique<luil::caption_element>(std::move(caption)) };
            element->arrange({ .slot = { 0.0f, 0.0f, width, caption_height }, .scale = scale, .style = style });
            root->add(std::move(element));
            top = caption_height;
        }

        luil::app_bar_config bar {};
        bar.title = nested ? page_title(page_) : std::u8string { u8"luil mobile demo" };
        if (nested)
            bar.navigation = luil::app_bar_button { .glyph = luil::codicons::icon_arrow_left, .label = u8"뒤로", .action = luil::make_message_action(back_intent {}) };
        const float bar_height { luil::app_bar_element::height_for(bar) * scale };
        auto app_bar { std::make_unique<luil::app_bar_element>(std::move(bar)) };
        app_bar->arrange({ .slot = { 0.0f, top, width, bar_height }, .scale = scale, .style = style });
        root->add(std::move(app_bar));
        top += bar_height;

        const float body_width { width / scale };
        const float body_height { (height - top) / scale };
        // 기기 페이지의 전환 label이 읽는 상태다. 도는 동안은 tree를 다시 짓지 않으므로 시작 frame의 값이 끝 tick까지 남는다.
        //  - 시작 시각을 아직 적지 않은 전환은 이 frame에서 시작하므로 도는 중이다.
        device_.set_page_transition_turning(
            page_motion_.prior != nullptr
            && (page_motion_pending_ || luil::page_transition_finished(page_motion_, frame_time_) == false)
        );
        // 바뀌는 자리는 늘 화면 전환 요소로 감싼다. 떠나는 화면이 없으면 새 화면만 그리는 껍질이다.
        //  - 들어오는 본문(인자)을 다 지은 뒤 새 전환의 시작 시각을 적는다. 요소는 전환을 만들 때 복사하므로 그 앞이어야 한다.
        //    처음 가는 무거운 페이지는 짓는 데 전환 길이보다 오래 걸려, 메시지 시각에서 세면 첫 그림에 이미 끝나 밀기가 보이지 않는다.
        //    배치와 첫 그리기에 드는 시간은 이 시각 뒤라 세지 않는다.
        const auto wrap = [this](std::unique_ptr<luil::ui_element> content) {
            if (page_motion_pending_)
            {
                page_motion_.started = std::chrono::steady_clock::now();
                page_motion_pending_ = false;
            }
            return std::make_unique<luil::page_transition_element>(luil::page_transition_config { u8"page", page_motion_ }, std::move(content));
        };
        std::unique_ptr<luil::ui_element> body {};
        const luil::ui_element* moving { nullptr };
        if (wide)
        {
            luil::stack_config row_config {};
            row_config.direction = luil::stack_direction::row;
            auto row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"two-pane" }, row_config) };
            row->add(make_navigation(navigation_width, body_height, scale, true), navigation_width);
            auto pane { wrap(make_page(shown, body_width - navigation_width, body_height, scale)) };
            moving = pane.get();
            row->add_flexible(std::move(pane));
            body = std::move(row);
        }
        else
        {
            body = wrap(make_body_page(page_, false, body_width, body_height, scale));
            moving = body.get();
        }
        body->arrange({ .slot = { 0.0f, top, width, height - top }, .scale = scale, .style = style });
        // 다음 이동에서 떠나는 화면을 이 자리와 배율로 짓는다.
        motion_slot_ = moving->bounds();
        motion_scale_ = scale;
        motion_wide_ = wide;
        root->add(std::move(body));

        // 오버레이들: dialog는 화면을 덮고 토스트는 아래쪽에 쌓인다.
        //  - scrim과 시트 바탕은 안전 영역 밖(상태 표시줄·제스처 막대 자리)까지 칠한다.
        if (shown == page_basics)
            basics_.add_overlay(*root, width, height, scale, metrics_.surface, app_style);
        // 시트는 창 전체에 겹친다. 열림은 페이지의 상태라 회전·화면 분할 뒤에도 다시 선다.
        if (shown == page_sheets)
            sheets_.add_overlay(*root, width, height, scale, metrics_.surface, frame_time_, app_style);
        // 안내 풍선은 이번 frame에 배치한 root에서 대상의 보이는 자리를 찾는다.
        if (auto toasts { toasts_.make_overlay(root.get()) }; toasts != nullptr)
        {
            // 풍선은 배치 때 글을 잰다. tree에 싣는 스타일이라야 잰 줄과 그린 글이 맞는다.
            toasts->arrange({ .slot = { 0.0f, 0.0f, width, height }, .scale = scale, .style = style });
            root->add(std::move(toasts));
        }

        auto frame { std::make_shared<luil::ui_frame>() };
#if defined(__APPLE__)
        if (shown == page_popups)
        {
            frame->file_dialog = save_.request();
            if (const auto* pending { save_.confirmation() }; pending != nullptr)
            {
                luil::message_box_config box {};
                box.owner = u8"replace-sample";
                box.title = u8"기존 파일을 교체할까요?";
                box.body = pending->paths.front() + u8"\n교체하면 기존 내용이 사라진다.";
                box.severity = luil::ui_severity::warning;
                box.control_size = touch_height;
                box.buttons = { luil::message_box_cancel(), luil::message_box_button { .key = u8"replace", .text = u8"교체", .role = luil::message_box_role::destructive } };
                box.result = [id = pending->id](const std::u8string_view key) {
                    return luil::make_app_action(confirm_save { id, key == u8"replace" });
                };
                auto dialog { luil::make_message_box(std::move(box)) };
                dialog->arrange({ .slot = { 0.0f, 0.0f, width, height }, .scale = scale, .surface = metrics_.surface, .style = style });
                root->add(std::move(dialog));
            }
        }
#endif
        // 팔레트와 그리기 치수는 tree가 지닌 스타일에서 읽는다.
        frame->tree = std::make_shared<const luil::ui_tree>(std::move(root), app_style);
        frame->appearance = theme_.appearance();
        // 기기 요청은 앱 상태라 어느 페이지를 보든 실린다.
        frame->device = device_.request();
        // 검사기도 앱 상태 하나로 켠다. 켠 채 다른 페이지를 들여다볼 수 있다.
        frame->inspector = inspector_.config();
        // 코드 글꼴은 이름을 줘야 고정폭이 된다. 비워 두면 UI 글꼴(비례폭)로 그려 코드 칸의 열이 맞지 않는다.
        //  - iOS는 늘 있는 Menlo, Android는 시스템 글꼴 목록(fonts.xml)의 monospace 가족이다.
#if defined(__APPLE__)
        frame->fonts.code_family = u8"Menlo";
#else
        frame->fonts.code_family = u8"monospace";
#endif
        // popup은 이번 frame에서 배치된 element의 자리를 쓴다. 보이는 페이지의 것만 단다.
        if (shown == page_tabs)
            frame->popups = tabs_.make_popups(scale, app_style);
        if (shown == page_popups)
            frame->popups = popups_.make_popups(scale, { 0.0f, 0.0f, width, height }, app_style);
        // 날짜 칸 popup의 초점 요청이다. 이 페이지만 요청을 내므로 번호를 그대로 싣는다.
        if (shown == page_popups)
            frame->focus = popups_.make_focus_request();
        // 뒤로 가기는 열린 dialog·시트·덮개 안내 풍선을 먼저 닫고, 그다음 좁은 화면의 페이지를 닫는다. 맨 앞 화면이면 비워
        // 두어 플랫폼의 기본 동작(앱을 떠나기)을 받는다. popup은 host가 그보다 먼저 닫는다.
        //  - 비modal 풍선은 닫기 단추로만 닫아 뒤로 가기를 받지 않는다. 페이지를 떠나면 셸이 닫는다.
        if (shown == page_basics && basics_.dialog_open())
            frame->back = [action = basics_.back_action()] { return action; };
        else if (shown == page_sheets && sheets_.sheet_open())
            frame->back = [action = sheets_.back_action()] { return action; };
        else if (shown == page_toasts && toasts_.back_closes_tip())
            frame->back = [action = toasts_.back_action()] { return action; };
        else if (nested)
            frame->back = [] { return luil::make_app_action(back_intent {}); };
#if defined(__APPLE__)
        if (const auto* pending { save_.confirmation() }; pending != nullptr)
            frame->back = [id = pending->id] { return luil::make_app_action(confirm_save { id, false }); };
#endif
        return frame;
    }

    std::unique_ptr<luil::ui_element> mobile_driver::make_navigation(const float width, const float height, const float scale, const bool highlight)
    {
        // 넓은 화면은 고른 페이지(없으면 첫 페이지)의 칸을 칠하고, 좁은 화면은 칠하지 않고 다음 장 표시를 둔다.
        std::u8string_view selected {};
        if (highlight)
            selected = page_.empty() ? page_basics : std::u8string_view { page_ };
        return wrap_scroll(u8"navigation", make_page_list(width, selected, highlight == false, scale), height, scale);
    }

    std::unique_ptr<luil::ui_element> mobile_driver::make_page(const std::u8string& page, const float width, const float height, const float scale)
    {
        // 화면을 채우는 페이지다. 안에서 저마다 흘린다 (목록, 탭 판, 확대 보기).
        if (page == page_lists)
            return lists_.build(width, height, scale, theme_.style());
        if (page == page_tabs)
            return tabs_.build(width, height, scale);
        if (page == page_zoom)
            return zoom_.build(width, height, scale, theme_.style());
        if (page == page_ink)
            return ink_.build(width, height, scale, theme_.style());
        // 위에서 아래로 흘려 보는 페이지다.
        if (page == page_groups)
            return wrap_scroll(page, groups_.build(width, scale, theme_.style()), height, scale);
        if (page == page_toasts)
            return wrap_scroll(page, toasts_.build(width, scale, theme_.style()), height, scale);
        if (page == page_popups)
            return wrap_scroll(page, popups_.build(width, scale, theme_.style()), height, scale);
        if (page == page_inspector)
            return wrap_scroll(page, inspector_.build(width, scale, theme_.style()), height, scale);
        if (page == page_theme)
            return wrap_scroll(page, theme_.build(width, scale), height, scale);
        if (page == page_sheets)
            return wrap_scroll(page, sheets_.build(width, scale, theme_.style()), height, scale);
        if (page == page_device)
            return wrap_scroll(page, device_.build(width, scale, metrics_, theme_.style()), height, scale);
        if (page == page_smb)
            return wrap_scroll(page, smb_.build(width, scale, theme_.style()), height, scale);
        if (page == page_files)
            return wrap_scroll(page, files_.build(width, scale, theme_.style()), height, scale);
        return wrap_scroll(page, basics_.build(width, scale, theme_.style()), height, scale);
    }

    std::unique_ptr<luil::ui_element> mobile_driver::wrap_scroll(std::u8string owner, page_content content, const float height, const float scale)
    {
        // 내용이 화면보다 짧으면 흘리지 않는다. 다듬은 값을 상태에 되돌려 다음 쓸기가 범위 밖에서
        // 시작하지 않게 한다.
        float& offset { scrolls_[owner] };
        offset = luil::clamp_scroll(content.height, height, offset);
        auto view { std::make_unique<luil::scroll_view_element>(luil::ui_element_id { kind_page_scroll, owner }, luil::scroll_view_config { content.height, offset }) };
        view->set_content(std::move(content.element));
        // 휠과 터치 쓸기가 같은 메시지로 온다.
        view->set_scroll_source(luil::scroll_source {
            .scroll = [owner](const float delta) { return luil::make_app_action(scroll_intent { owner, delta }); },
            .scale = scale,
        });
        return view;
    }

    luil::app_message mobile_driver::make_close_message()
    {
        return luil::app_message { close_intent {} };
    }

    bool mobile_driver::shutdown_completed() const
    {
        return closed_.load();
    }

    std::optional<std::chrono::steady_clock::time_point> mobile_driver::next_tick()
    {
        std::optional<std::chrono::steady_clock::time_point> next { toasts_.next_expiry() };
        // 놓은 뒤 도는 시트다. 마지막으로 지은 frame의 시각에서 센다. 그 frame이 도는 중이었다면 한 frame 뒤에 하나를 더 지어
        // 멈춘 모습으로 끝낸다 (지금 시각에서 세면 그 사이에 끝난 스프링이 "도는 중" 표시를 남긴 채 잠든다).
        if (const auto sheet { sheets_.next_update(frame_time_) }; sheet.has_value() && (next.has_value() == false || *sheet < *next))
            next = sheet;
        // 페이지 전환은 끝 시각 하나를 싣는다. 도는 동안의 frame은 요소의 예고가 다시 그린다.
        if (const auto end { luil::page_transition_end(page_motion_) }; end.has_value() && (next.has_value() == false || *end < *next))
            next = end;
        return next;
    }

    void mobile_driver::tick(const std::chrono::steady_clock::time_point now)
    {
        toasts_.prune();
        // 끝난 전환은 놓는다. 다음 frame은 prior 없는 tree라 덮개가 걷혀 손가락이 풀린다.
        //  - 시작 시각을 아직 적지 않은 전환은 메시지 시각에서 센 끝이라 놓지 않는다.
        if (page_motion_.prior != nullptr && page_motion_pending_ == false && luil::page_transition_finished(page_motion_, now))
            page_motion_ = {};
    }

    // 표는 page test가 함께 보도록 `common.cpp`에 둔다.
    std::optional<luil::text_input_target> mobile_policy::text_target_of(const luil::ui_element_kind kind) const
    {
        return text_target_of_kind(kind);
    }

    luil::input_action mobile_policy::make_text_edit_action(const luil::text_edit_request& request) const
    {
        return luil::make_app_action(edit_intent { request });
    }

    luil::input_action mobile_policy::make_text_composition_action(const luil::text_composition_event& event) const
    {
        return luil::make_app_action(composition_intent { event });
    }

    std::optional<luil::menu_kinds> mobile_policy::menu() const
    {
        return luil::menu_kinds { luil::ui_element_kind::menu, luil::ui_element_kind::menu_item };
    }

    std::vector<luil::input_action> mobile_policy::close_menu() const
    {
        return { luil::make_app_action(popup_close_intent {}) };
    }

    std::vector<luil::input_action> mobile_policy::on_wheel(const luil::ui_tree& tree, const luil::mouse_wheel_event& event, const float scroll_delta)
    {
        // 표를 든 페이지가 먼저다. 표 없는 짝은 좌표를 덮는 아무 흘리는 창이나 답해, 순서를 뒤집으면
        // 표가 이름 댄 것을 감싼 페이지 창이 휠을 먼저 삼킨다.
        if (auto actions { lists_page::route_wheel(tree, event, scroll_delta) }; actions.empty() == false)
            return actions;
        if (auto actions { tabs_page::route_wheel(tree, event, scroll_delta) }; actions.empty() == false)
            return actions;
        return luil::route_wheel(tree, event, scroll_delta);
    }

    std::vector<luil::input_action> mobile_policy::on_focus_moved(const luil::ui_tree& tree, const luil::ui_element_id& focused)
    {
        if (auto actions { lists_page::route_reveal(tree, focused) }; actions.empty() == false)
            return actions;
        if (auto actions { tabs_page::route_reveal(tree, focused) }; actions.empty() == false)
            return actions;
        return luil::route_reveal(tree, focused);
    }

    std::vector<luil::input_action> mobile_policy::on_key(const luil::ui_tree*, const luil::key_pressed_event& event, const luil::interaction_snapshot& snapshot)
    {
        // 읽기 전용 안내 칸에 초점이 있는 채 닿은 Ctrl+Z·Ctrl+Y다. 칸이 삼키지 않고 넘긴 키를 기본 페이지가 센다.
        if (const auto undo { demo::readonly_undo_key_of(event, snapshot, kind_readonly_input) }; undo.has_value())
            return { luil::make_app_action(*undo) };
        // 토스트는 어느 페이지에서나 뜨므로 이 키도 페이지를 가리지 않는다.
        if (auto actions { toasts_page::route_key(event) }; actions.empty() == false)
            return actions;
        if (event.key == luil::key_code::volume_up || event.key == luil::key_code::volume_down)
            return { luil::make_app_action(volume_key_intent { event.key == luil::key_code::volume_up, event.repeat }) };
        return {};
    }

    luil::app_message make_metrics_message(const luil::window_metrics& metrics)
    {
        return luil::app_message { window_metrics_intent { metrics.width, metrics.height, metrics.scale, metrics.width_class, luil::window_surface(metrics), metrics.reduce_motion } };
    }
}

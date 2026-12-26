// luil tool window — 테두리 없는 작은 도구 창을 주 창으로 쓰는 macOS 예제다 (늘 위·투명 바탕·직접 그린 머릿줄).
//
// macOS host의 창 설정과 popup 판을 한자리에서 본다 (docs/concepts/build-system.md의 macOS 표).
//  - 주 창은 `borderless`·`layered`·둥근 모서리다. 머릿줄은 `caption_element`이고 앱 단추(늘 위 고정)를 담는다.
//  - "자세히"는 창 오른쪽 곁에, "목록"은 창 아래로 펼쳐지는 popup이다. 둘 다 창 밖에 선다.
//  - "여기에 머무르기"에 머무르면 곁에 미리보기 카드가 선다 (`hover_dwell`). 앱이 뒤에 있어도 선다.
//  - `--tray`면 메뉴 막대에 상태 항목을 세우고, 누르면 그 항목 아래에 끝을 맞춘 popup이 선다 (`ui_popup::system_anchor`).
//    판의 단추로 주 창을 숨기고, 항목 글을 늘이고, 항목을 거둔다 (popup-system-anchor-design.md).
//  - popup은 실제 크기·배율을 받아(`ui_popup::metrics`) 그 배율로 tree를 배치한다. 판의 "판 늘이기"는 판을 화면보다 길게 늘여
//    보이는 영역과 내용이 갈리게 한다 (popup-metrics-design.md).
//  - `--fields`면 글 칸과 단축키 잡기 칸을 더하고, `--windows`면 독립 보조 창(`free`)과 소유된 보조 창(`owned`)을 함께 연다.
//    둘 다 메뉴 막대의 단축키(가리기·최소화)를 볼 때 쓴다. 앱에 온 키(`key …`)와 주 창의 닫힘 훅(`close hook`)도 적는다.
//  - `--webview`면 머릿줄 아래를 웹뷰가 채운다. 처음 Command+W는 앱이 쓰고(`tab closed`) 다음 것은 쓰지 않아 창이 닫힌다.
//    페이지는 받은 누름과 키를 알린다(`page …`).
//  - 배치 보고·끌기 중 자리 고치기·popup 최종 자리·popup metrics를 stderr에 `luil tool:` 줄로 적는다. tests/macos의 입력 대본이 그 줄을 본다.
//
// 인자: --smoke-test, --tray, --keep-popups("자세히" 카드가 활성 전환에 닫히지 않는다), --titled(시스템 제목 막대), --opaque(불투명 바탕), --click-through(알파 0 자리의 누름을 뒤로), --topmost, --all-spaces, --accessory, --active-hover,
//       --fields, --windows, --webview, --no-standard-menu(가리기·최소화 항목과 단축키를 끈다), --language=<태그>(라이브러리 글의 언어. Command+L이 ko와 en을 바꾼다),
//       --placement=x,y,w,h[,max], --position=x,y, --clamp-top=<y>(끌기 중 창 위 끝의 하한)

#include "luil/luil.h"
#include "luil/macos/macos_app.h"
#include "luil/generated/codicons.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace tool {
    constexpr luil::ui_element_kind kind_layout { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_button { luil::application_element_kind(1) };
    constexpr luil::ui_element_kind kind_label { luil::application_element_kind(2) };
    constexpr luil::ui_element_kind kind_note { luil::application_element_kind(3) };
    constexpr luil::text_input_target target_note { static_cast<luil::text_input_target>(1) };

    struct metrics_intent
    {
        float width { 0.0f };
        float height { 0.0f };
        float scale { 1.0f };
    };

    struct close_intent
    {
    };

    // 글 칸의 편집과 조합 표시다.
    struct edit_intent
    {
        luil::text_edit_request request {};
    };

    struct composition_intent
    {
        luil::text_composition_event event {};
    };

    // 라이브러리 글의 언어를 ko와 en 사이에서 바꾼다.
    struct language_intent
    {
    };

    // 웹뷰의 사건 하나다.
    struct page_intent
    {
        luil::webview_event event {};
    };

    // 앱이 쓴 Command+W다. 탭 하나를 닫은 셈이다.
    struct tab_close_intent
    {
    };

    // 바라는 고정 상태다. 뒤집자는 메시지가 아니라 목표 값을 나른다 — 한 frame에 두 번 와도 같은 상태가 된다.
    struct pin_intent
    {
        bool pinned { false };
    };

    struct detail_intent
    {
        bool open { false };
    };

    struct list_intent
    {
        bool open { false };
    };

    struct pick_intent
    {
        int index { 0 };
    };

    struct dwell_intent
    {
        bool open { false };
    };

    // 상태 항목을 눌렀다. 판을 열고 닫는다.
    struct tray_select_intent
    {
        bool keyboard { false };
    };

    // 항목 판의 닫힘 계기다.
    struct tray_dismiss_intent
    {
        luil::popup_dismiss_reason reason { luil::popup_dismiss_reason::pointer_press_outside };
    };

    // 항목 판의 단추다.
    enum class tray_command
    {
        hide_main,
        longer_text,
        remove_icon,
        taller,
    };

    struct tray_command_intent
    {
        tray_command command { tray_command::hide_main };
    };

    [[nodiscard]] const char* reason_name(const luil::popup_dismiss_reason reason)
    {
        switch (reason)
        {
        case luil::popup_dismiss_reason::pointer_press_outside:
            return "pointer_press_outside";
        case luil::popup_dismiss_reason::wheel_scrolled:
            return "wheel_scrolled";
        case luil::popup_dismiss_reason::escape_key:
            return "escape_key";
        case luil::popup_dismiss_reason::surface_moved:
            return "surface_moved";
        case luil::popup_dismiss_reason::surface_resized:
            return "surface_resized";
        case luil::popup_dismiss_reason::activation_changed:
            return "activation_changed";
        case luil::popup_dismiss_reason::anchor_closed:
            return "anchor_closed";
        }
        return "unknown";
    }

    struct placed_intent
    {
        std::u8string id {};
        luil::rect_f bounds {};
    };

    // popup 하나의 실제 크기·배율이다 (`ui_popup::metrics`).
    struct popup_metrics_intent
    {
        std::u8string id {};
        luil::popup_metrics metrics {};
    };

    // popup 하나가 열린 동안 받은 metrics다. 그 배율로 popup의 tree를 배치하고, 판을 열 때마다 처음부터 센다.
    struct popup_metrics_seen
    {
        luil::popup_metrics last {};
        int count { 0 };
    };

    void log(const std::string& line)
    {
        std::fprintf(stderr, "luil tool: %s\n", line.c_str());
    }

    [[nodiscard]] std::string text(const std::u8string& value)
    {
        return { value.begin(), value.end() };
    }

    [[nodiscard]] std::unique_ptr<luil::text_button_element> make_button(const std::u8string& owner, std::u8string label, luil::ui_action action)
    {
        auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_button, owner }, luil::text_button_config { .text = std::move(label) }) };
        button->set_action(luil::ui_trigger::left_click, std::move(action));
        return button;
    }

    // 앱에 온 키 하나를 적는다. 메뉴가 먼저 받은 단축키는 여기 오지 않는다.
    void log_key(const char* const where, const luil::key_pressed_event& event)
    {
        log(std::string { where } + " " + text(luil::shortcut_label({ event.key })) + " cmd=" + (event.meta ? "1" : "0") + " option=" + (event.alt ? "1" : "0")
            + " shift=" + (event.shift ? "1" : "0") + " control=" + (event.control ? "1" : "0"));
    }

    class tool_policy final : public luil::interaction_policy
    {
    public:
        explicit tool_policy(const bool tab_open)
            : tab_open_ { tab_open }
        {
        }

        [[nodiscard]] std::optional<luil::text_input_target> text_target_of(const luil::ui_element_kind kind) const override
        {
            return kind == kind_note ? std::optional { target_note } : std::nullopt;
        }

        [[nodiscard]] luil::input_action make_text_edit_action(const luil::text_edit_request& request) const override
        {
            return luil::make_app_action(edit_intent { request });
        }

        [[nodiscard]] luil::input_action make_text_composition_action(const luil::text_composition_event& event) const override
        {
            return luil::make_app_action(composition_intent { event });
        }

        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree* tree, const luil::key_pressed_event& event, const luil::interaction_snapshot& snapshot) override
        {
            static_cast<void>(tree);
            static_cast<void>(snapshot);
            log_key("key", event);
            if (luil::chord_of(event) == luil::key_chord { luil::key_code::key_l, true })
                return { luil::make_app_action(language_intent {}) };
            if (tab_open_ && luil::chord_of(event) == luil::key_chord { luil::key_code::key_w, true })
            {
                tab_open_ = false;
                return { luil::make_app_action(tab_close_intent {}) };
            }
            return {};
        }

    private:
        // 다음 Command+W를 앱이 쓰는가다. input thread만 만진다.
        bool tab_open_ { false };
    };

    struct tool_options
    {
        bool pinned { false };
        bool tray { false };
        bool keep_popups { false };
        bool fields { false };
        bool windows { false };
        bool webview { false };
    };

    // popup을 여닫는 단추다 (본체 없는 분할 버튼).
    //  - 글자 단추는 펼침을 알리지 않아, 열린 popup의 단추를 다시 누르면 바깥 누름에 닫혔다가 뗌에 도로 열린다
    //    (menu-focus-fixes-design.md의 X-4).
    [[nodiscard]] std::unique_ptr<luil::split_button_element> make_opener(const std::u8string& owner, std::u8string label, const bool open, std::function<luil::input_action(bool open)> set_open)
    {
        luil::split_button_config config {};
        config.owner = owner;
        config.look.text = std::move(label);
        config.open = open;
        config.set_open = std::move(set_open);
        return std::make_unique<luil::split_button_element>(std::move(config));
    }

    [[nodiscard]] std::unique_ptr<luil::label_element> make_label(const std::u8string& owner, std::u8string value)
    {
        luil::label_config config {};
        config.text = std::move(value);
        config.font_size = 13.0f;
        config.color = luil::label_color_role::primary;
        return std::make_unique<luil::label_element>(luil::ui_element_id { kind_label, owner }, config);
    }

    // popup 판의 tree다. 바탕은 표면이 칠하고 (둥근 판은 시스템이 잘라 낸다), 안에 글 줄을 쌓는다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_popup_tree(const float width, const float height, const float scale, std::unique_ptr<luil::stack_element> column)
    {
        auto root { std::make_unique<luil::root_element>() };
        root->arrange({ { 0.0f, 0.0f, width * scale, height * scale }, scale });
        column->arrange({ { 0.0f, 0.0f, width * scale, height * scale }, scale });
        root->add(std::move(column));
        return std::make_shared<const luil::ui_tree>(std::move(root));
    }

    class tool_driver final : public luil::logic_driver
    {
    public:
        explicit tool_driver(const tool_options& options)
            : pinned_ { options.pinned }
            , tray_ { options.tray }
            , keep_popups_ { options.keep_popups }
            , fields_ { options.fields }
            , windows_ { options.windows }
            , webview_ { options.webview }
        {
        }

        void handle(luil::app_message message) override
        {
            if (message.get<close_intent>() != nullptr)
            {
                closed_.store(true);
                return;
            }
            if (const auto* const metrics { message.get<metrics_intent>() }; metrics != nullptr)
                metrics_ = *metrics;
            else if (const auto* const edit { message.get<edit_intent>() }; edit != nullptr)
            {
                luil::apply_text_edit(note_, edit->request);
                log("note \"" + text(note_.text) + "\"");
            }
            else if (const auto* const composition { message.get<composition_intent>() }; composition != nullptr)
                composition_ = composition->event.composing ? std::optional { composition->event } : std::nullopt;
            else if (message.get<language_intent>() != nullptr)
            {
                const auto current { luil::text_languages() };
                const bool korean { current.has_value() && current->empty() == false && current->front() == u8"ko" };
                const std::vector<std::u8string> next { korean ? u8"en" : u8"ko" };
                luil::set_text_languages(next);
                log("language " + text(next.front()));
            }
            else if (message.get<tab_close_intent>() != nullptr)
                log("tab closed");
            else if (const auto* const page { message.get<page_intent>() }; page != nullptr)
            {
                if (page->event.kind == luil::webview_event_kind::web_message_received)
                    log("page " + text(page->event.message));
            }
            else if (const auto* const pin { message.get<pin_intent>() }; pin != nullptr)
            {
                pinned_ = pin->pinned;
                log(std::string { "pinned " } + (pinned_ ? "1" : "0"));
            }
            else if (const auto* const detail { message.get<detail_intent>() }; detail != nullptr)
            {
                detail_ = detail->open;
                if (detail_ == false)
                    popup_metrics_.erase(u8"detail");
            }
            else if (const auto* const list { message.get<list_intent>() }; list != nullptr)
                list_ = list->open;
            else if (const auto* const dwell { message.get<dwell_intent>() }; dwell != nullptr)
            {
                dwell_ = dwell->open;
                log(std::string { "dwell " } + (dwell_ ? "1" : "0"));
            }
            else if (const auto* const pick { message.get<pick_intent>() }; pick != nullptr)
            {
                list_ = false;
                log("picked " + std::to_string(pick->index));
            }
            else if (const auto* const select { message.get<tray_select_intent>() }; select != nullptr)
            {
                tray_open_ = tray_open_ == false;
                tray_tall_ = false;
                popup_metrics_.erase(u8"tray-panel");
                log(std::string { "tray select keyboard=" } + (select->keyboard ? "1" : "0") + " open=" + (tray_open_ ? "1" : "0"));
            }
            else if (const auto* const dismissed { message.get<tray_dismiss_intent>() }; dismissed != nullptr)
            {
                // 남기는 계기는 빈 액션이라 여기 오지 않는다.
                tray_open_ = false;
                tray_tall_ = false;
                popup_metrics_.erase(u8"tray-panel");
                // 항목이 사라졌으면 숨은 주 창을 되살릴 길이 없어 보인다. 항목을 거둔 frame에 함께 보이면 주 창이 키 창이 되며
                // 판에 `activation_changed`가 먼저 가므로, 닫힘 계기를 받은 뒤에 보인다.
                if (dismissed->reason == luil::popup_dismiss_reason::anchor_closed)
                    main_hidden_ = false;
                log(std::string { "tray dismissed " } + reason_name(dismissed->reason));
            }
            else if (const auto* const command { message.get<tray_command_intent>() }; command != nullptr)
                switch (command->command)
                {
                case tray_command::hide_main:
                    main_hidden_ = true;
                    log("tray main hidden");
                    break;
                case tray_command::longer_text:
                    tray_text_ = u8"tool · 훨씬 길게 늘인 상태 글";
                    log("tray text longer");
                    break;
                case tray_command::remove_icon:
                    tray_ = false;
                    log("tray removed");
                    break;
                case tray_command::taller:
                    tray_tall_ = true;
                    log("tray taller");
                    break;
                }
            else if (const auto* const reported { message.get<popup_metrics_intent>() }; reported != nullptr)
            {
                // 같은 값은 host가 거른다. 여기 온 것은 판이 처음 선 것이거나 크기·배율이 바뀐 것이다.
                popup_metrics_seen& seen { popup_metrics_[reported->id] };
                seen.last = reported->metrics;
                ++seen.count;
                const luil::popup_metrics& value { reported->metrics };
                const float logical_height { reported->id == u8"tray-panel" ? tray_panel_height() : 140.0f };
                const float logical_width { reported->id == u8"tray-panel" ? 240.0f : 220.0f };
                // 내용은 앱이 실은 논리 크기에 배율을 곱한 것이고, 보이는 영역은 그보다 크지 않다.
                const bool match { value.content_width == std::round(logical_width * value.scale)
                    && value.content_height == std::round(logical_height * value.scale)
                    && value.width <= value.content_width
                    && value.height <= value.content_height
                };
                char scale[16] {};
                std::snprintf(scale, sizeof(scale), "%.2f", static_cast<double>(value.scale));
                log("popup metrics " + text(reported->id) + " n=" + std::to_string(seen.count) + " visible=" + std::to_string(static_cast<int>(value.width)) + "x"
                    + std::to_string(static_cast<int>(value.height)) + " content=" + std::to_string(static_cast<int>(value.content_width)) + "x"
                    + std::to_string(static_cast<int>(value.content_height)) + " scale=" + scale + " clipped=" + (value.clipped() ? "1" : "0") + " match=" + (match ? "1" : "0"));
            }
            else if (const auto* const placed { message.get<placed_intent>() }; placed != nullptr)
                log("placed " + text(placed->id) + " " + std::to_string(static_cast<int>(placed->bounds.x)) + " " + std::to_string(static_cast<int>(placed->bounds.y)) + " "
                    + std::to_string(static_cast<int>(placed->bounds.width)) + " " + std::to_string(static_cast<int>(placed->bounds.height)));
        }

        [[nodiscard]] std::shared_ptr<const luil::ui_frame> make_frame() override
        {
            const float scale { metrics_.scale > 0.0f ? metrics_.scale : 1.0f };
            const float width { metrics_.width > 0.0f ? metrics_.width : 320.0f * scale };
            const float height { metrics_.height > 0.0f ? metrics_.height : 200.0f * scale };

            auto root { std::make_unique<luil::root_element>() };
            root->arrange({ { 0.0f, 0.0f, width, height }, scale });

            // 투명 바탕의 창이라 판을 tree가 칠한다. 모서리는 창(`corner_radius`)이 같은 반지름으로 자른다.
            luil::panel_config background_config {};
            background_config.background = [](const luil::ui_color_palette& palette) { return palette.window_background; };
            background_config.corner_radius = 10.0f;
            auto background { std::make_unique<luil::panel_element>(luil::ui_element_id { kind_layout, u8"background" }, background_config) };
            background->arrange({ { 0.0f, 0.0f, width, height }, scale });
            root->add(std::move(background));

            // 머릿줄이다. 제목 막대가 있는 창에서는 자리를 차지하지 않고, 앱 단추는 시스템 제목 막대에 선다.
            luil::caption_config caption_config {};
            caption_config.title = u8"tool";
            caption_config.minimize_tooltip = u8"최소화";
            caption_config.maximize_tooltip = u8"최대화 / 복원";
            caption_config.close_tooltip = u8"닫기";
            caption_config.app_buttons.push_back(luil::caption_app_button {
                .key = u8"pin",
                .glyph = pinned_ ? luil::codicons::icon_pinned : luil::codicons::icon_pin,
                .tooltip = pinned_ ? u8"늘 위 고정 풀기" : u8"늘 위에 고정",
                .action = luil::make_message_action(pin_intent { pinned_ == false }),
            });
            const float caption_height { luil::caption_element::height_for(caption_config) * scale };
            auto caption { std::make_unique<luil::caption_element>(caption_config) };
            caption->arrange({ { 0.0f, 0.0f, width, caption_height }, scale });
            root->add(std::move(caption));

            luil::stack_config column_config {};
            column_config.padding = luil::edge_insets::all(12.0f);
            column_config.spacing = 8.0f;
            auto column { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"column" }, column_config) };
            column->add(make_opener(u8"details", u8"자세히", detail_, [](const bool open) -> luil::input_action { return luil::app_message { detail_intent { open } }; }), { .length = 28.0f, .cross_length = 140.0f });
            column->add(make_opener(u8"list", u8"목록", list_, [](const bool open) -> luil::input_action { return luil::app_message { list_intent { open } }; }), { .length = 28.0f, .cross_length = 140.0f });
            auto hover { make_button(u8"hover", u8"여기에 머무르기", luil::make_message_action(dwell_intent { false })) };
            hover->set_hover_dwell(luil::hover_dwell_target {
                .delay = std::chrono::milliseconds { 300 },
                .on_dwell = luil::make_message_action(dwell_intent { true }),
                .on_end = luil::make_message_action(dwell_intent { false }),
            });
            column->add(std::move(hover), { .length = 28.0f, .cross_length = 140.0f });
            column->add(make_label(u8"status", pinned_ ? u8"늘 위에 있다" : u8"보통 높이에 있다"), 18.0f);
            if (fields_)
            {
                column->add(std::make_unique<luil::text_input_element>(luil::ui_element_id { kind_note }, luil::make_text_input_view(note_, composition_, target_note), luil::text_input_config {}),
                    { .length = 28.0f, .cross_length = 140.0f });
                auto capture { make_button(u8"capture", u8"단축키", [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; }) };
                capture->set_key_capture(luil::key_capture_target {
                    .on_key = [](const luil::key_pressed_event& event) -> std::vector<luil::input_action> {
                        log_key("capture", event);
                        return {};
                    },
                });
                column->add(std::move(capture), { .length = 28.0f, .cross_length = 140.0f });
            }
            auto frame { std::make_shared<luil::ui_frame>() };
            std::unique_ptr<luil::ui_element> content { std::move(column) };
            if (webview_)
            {
                frame->webviews.push_back(make_page());
                content = std::make_unique<luil::webview_element>(luil::ui_element_id { luil::ui_element_kind::webview, u8"page" }, luil::webview_config { .webview = u8"page", .name = u8"페이지" });
            }
            content->arrange({ { 0.0f, caption_height, width, height - caption_height }, scale });
            root->add(std::move(content));
            if (windows_)
            {
                frame->windows.push_back(make_window(u8"free", u8"free tool", 40.0f, true, scale));
                frame->windows.push_back(make_window(u8"owned", u8"owned tool", 260.0f, false, scale));
            }
            // 불린 것을 적고 곧바로 끝낸다.
            if (fields_ || windows_ || webview_)
                frame->close = [] {
                    log("close hook");
                    return luil::input_action { luil::ui_command::application_exit };
                };
            frame->tree = std::make_shared<const luil::ui_tree>(std::move(root));
            frame->topmost = pinned_;
            const float logical_width { width / scale };
            const float logical_height { height / scale };
            const float logical_caption { caption_height / scale };

            // 창 오른쪽 곁의 세부 정보 카드다. 머무름으로도 선다.
            if (detail_ || dwell_)
            {
                luil::ui_popup popup {};
                popup.id = u8"detail";
                popup.x = logical_width + 8.0f;
                popup.y = logical_caption;
                popup.width = 220.0f;
                popup.height = 140.0f;
                const float popup_scale { scale_of(u8"detail", scale) };
                auto lines { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"detail-lines" }, column_config) };
                lines->add(make_label(u8"detail-title", dwell_ ? u8"미리보기" : u8"자세히"), 18.0f);
                lines->add(make_label(u8"detail-body", u8"이 카드는 창 곁에 선다."), 18.0f);
                popup.tree = make_popup_tree(popup.width, popup.height, popup_scale, std::move(lines));
                const bool from_dwell { dwell_ && detail_ == false };
                const bool keep { keep_popups_ };
                // 남기려면 빈 액션(std::monostate)을 돌려준다. 빈 `app_message`는 메시지 하나로 나가 그 frame에 "닫자고 했다"로
                // 남고 Esc를 삼킨다 (`take_popup_dismiss_action`).
                popup.dismiss = [from_dwell, keep](const luil::popup_dismiss_reason reason) -> luil::input_action {
                    if (from_dwell)
                        return {};
                    if (reason == luil::popup_dismiss_reason::surface_moved || reason == luil::popup_dismiss_reason::surface_resized)
                        return {};
                    // 창 test가 돌 때 앱의 활성화는 늦게 오기도 한다. 그 전환에 닫히지 않게 할 수 있다.
                    if (keep && reason == luil::popup_dismiss_reason::activation_changed)
                        return {};
                    return luil::app_message { detail_intent { false } };
                };
                popup.placed = [](const luil::rect_f& bounds) { return luil::app_message { placed_intent { u8"detail", bounds } }; };
                popup.metrics = [](const luil::popup_metrics& metrics) { return luil::app_message { popup_metrics_intent { u8"detail", metrics } }; };
                frame->popups.push_back(std::move(popup));
            }
            // 작은 창 밖으로 펼쳐지는 목록이다.
            if (list_)
            {
                luil::ui_popup popup {};
                popup.id = u8"list";
                popup.x = 12.0f;
                popup.y = logical_height - 24.0f;
                popup.width = 200.0f;
                popup.height = 8.0f * 32.0f + 24.0f;
                auto rows { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"list-rows" }, column_config) };
                for (int index { 0 }; index < 8; ++index)
                {
                    const std::string digits { std::to_string(index) };
                    const std::u8string number { digits.begin(), digits.end() };
                    rows->add(make_button(u8"row-" + number, u8"항목 " + number, luil::make_message_action(pick_intent { index })), 24.0f);
                }
                popup.tree = make_popup_tree(popup.width, popup.height, scale, std::move(rows));
                popup.dismiss = [](const luil::popup_dismiss_reason) -> luil::input_action { return luil::app_message { list_intent { false } }; };
                popup.placed = [](const luil::rect_f& bounds) { return luil::app_message { placed_intent { u8"list", bounds } }; };
                frame->popups.push_back(std::move(popup));
            }
            frame->main_hidden = main_hidden_;
            if (tray_)
            {
                luil::tray_icon icon {};
                icon.text = tray_text_;
                icon.tooltip = u8"luil tool";
                icon.activate = [](const luil::tray_icon_event& event) -> luil::input_action {
                    if (event.action != luil::tray_icon_action::select)
                        return {};
                    return luil::app_message { tray_select_intent { event.keyboard } };
                };
                frame->tray = std::move(icon);
            }
            // 상태 항목 아래에 오른쪽 끝을 맞춰 4점 띄운 판이다. 주 창이 숨어도 선다.
            if (tray_ && tray_open_)
            {
                luil::ui_popup popup {};
                popup.id = u8"tray-panel";
                popup.width = 240.0f;
                popup.height = tray_panel_height();
                popup.system_anchor = luil::popup_system_anchor {
                    .item = luil::popup_system_item::tray,
                    .edge = luil::popup_edge::bottom,
                    .alignment = luil::popup_alignment::end,
                    .gap = 4.0f,
                };
                auto rows { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"tray-rows" }, column_config) };
                rows->add(make_button(u8"tray-hide", u8"주 창 숨기기", luil::make_message_action(tray_command_intent { tray_command::hide_main })), 28.0f);
                rows->add(make_button(u8"tray-longer", u8"글 늘이기", luil::make_message_action(tray_command_intent { tray_command::longer_text })), 28.0f);
                rows->add(make_button(u8"tray-remove", u8"아이콘 없애기", luil::make_message_action(tray_command_intent { tray_command::remove_icon })), 28.0f);
                rows->add(make_button(u8"tray-taller", u8"판 늘이기", luil::make_message_action(tray_command_intent { tray_command::taller })), 28.0f);
                // 판은 주 창이 아니라 항목이 선 화면의 배율로 그린다. 처음 frame은 그 배율을 모르니 주 창 것을 빌리고, metrics가 오면 고친다.
                popup.tree = make_popup_tree(popup.width, popup.height, scale_of(u8"tray-panel", scale), std::move(rows));
                // 메뉴처럼 바깥 누름·Esc·활성 전환·항목 사라짐에 닫힌다. 주 창의 이동·크기는 남는다.
                popup.dismiss = [](const luil::popup_dismiss_reason reason) -> luil::input_action {
                    if (reason == luil::popup_dismiss_reason::surface_moved || reason == luil::popup_dismiss_reason::surface_resized)
                        return {};
                    return luil::app_message { tray_dismiss_intent { reason } };
                };
                popup.placed = [](const luil::rect_f& bounds) { return luil::app_message { placed_intent { u8"tray-panel", bounds } }; };
                popup.metrics = [](const luil::popup_metrics& metrics) { return luil::app_message { popup_metrics_intent { u8"tray-panel", metrics } }; };
                frame->popups.push_back(std::move(popup));
            }
            return frame;
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { close_intent {} };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed_.load();
        }

    private:
        // 받은 누름과 키를 앱에 알리고 키의 기본 동작을 막는 페이지다.
        [[nodiscard]] static luil::ui_webview make_page()
        {
            luil::ui_webview page {};
            page.id = u8"page";
            page.user_data_folder = u8"luil-tool-window";
            page.layer = luil::webview_layer::overlay;
            page.policy.allowed_schemes = { u8"data" };
            page.navigate_revision = 1;
            page.navigate_url = u8"data:text/html,%3Cbody%3E%3Cscript%3E"
                                u8"const%20send=text=%3Ewindow.chrome.webview.postMessage(text);"
                                u8"window.onmousedown=()=%3Esend('pressed');"
                                u8"window.onkeydown=event=%3E%7Bevent.preventDefault();send('key%20'.concat(event.key))%7D;"
                                u8"%3C/script%3Epage";
            page.on_event = [](luil::webview_event event) { return luil::app_message { page_intent { std::move(event) } }; };
            return page;
        }

        // 보조 창 하나다. 직접 그린 caption과 글 한 줄이다. 주 창 아래에 나란히 연다.
        [[nodiscard]] luil::ui_window make_window(const std::u8string& id, const std::u8string& title, const float x, const bool independent, const float scale) const
        {
            luil::ui_window window {};
            window.id = id;
            window.caption.title = title;
            window.x = x;
            window.y = 340.0f;
            window.width = 200.0f;
            window.height = 120.0f;
            window.independent = independent;
            auto root { std::make_unique<luil::root_element>() };
            root->arrange({ { 0.0f, 0.0f, window.width * scale, window.height * scale }, scale });
            const float caption_height { luil::caption_element::height_for(window.caption) * scale };
            auto caption { std::make_unique<luil::caption_element>(window.caption) };
            caption->arrange({ { 0.0f, 0.0f, window.width * scale, caption_height }, scale });
            root->add(std::move(caption));
            auto label { make_label(id, title) };
            label->arrange({ { 12.0f * scale, caption_height, (window.width - 24.0f) * scale, 24.0f * scale }, scale });
            root->add(std::move(label));
            window.tree = std::make_shared<const luil::ui_tree>(std::move(root));
            return window;
        }

        // 그 popup을 그릴 배율이다. 아직 metrics를 받지 못했으면 주 창의 배율이다.
        [[nodiscard]] float scale_of(const std::u8string& id, const float fallback) const
        {
            const auto found { popup_metrics_.find(id) };
            return found != popup_metrics_.end() && found->second.last.scale > 0.0f ? found->second.last.scale : fallback;
        }

        // 항목 판의 높이다. "판 늘이기"를 누르면 어느 화면보다도 길어 작업 영역에 맞춰 줄고 흘린다.
        [[nodiscard]] float tray_panel_height() const noexcept
        {
            return tray_tall_ ? 4000.0f : 160.0f;
        }

        metrics_intent metrics_ {};
        bool pinned_ { false };
        bool detail_ { false };
        bool list_ { false };
        bool dwell_ { false };
        bool tray_ { false };
        bool tray_open_ { false };
        bool main_hidden_ { false };
        bool tray_tall_ { false };
        bool keep_popups_ { false };
        bool fields_ { false };
        bool windows_ { false };
        bool webview_ { false };
        luil::text::text_edit_state note_ {};
        std::optional<luil::text_composition_event> composition_ {};
        std::u8string tray_text_ { u8"tool" };
        std::map<std::u8string, popup_metrics_seen> popup_metrics_ {};
        std::atomic<bool> closed_ { false };
    };

    // UI thread의 훅이다. 배치 보고와 끌기 중의 자리를 적고, 끌기 중 창 위 끝을 하한 아래로 내리지 않는다.
    class tool_delegate final : public luil::window_delegate
    {
    public:
        explicit tool_delegate(const std::optional<int> clamp_top)
            : clamp_top_ { clamp_top }
        {
        }

        [[nodiscard]] luil::app_message make_window_metrics_message(const float width, const float height, const float scale) override
        {
            return luil::app_message { metrics_intent { width, height, scale } };
        }

        [[nodiscard]] luil::app_message make_window_placement_message(const luil::window_placement& placement) override
        {
            log("placement " + std::to_string(placement.x) + " " + std::to_string(placement.y) + " " + std::to_string(placement.width) + " " + std::to_string(placement.height) + " max="
                + (placement.maximized ? "1" : "0") + " full=" + (placement.fullscreen ? "1" : "0"));
            return {};
        }

        void on_window_moving(luil::app_host& host, luil::screen_rect& bounds) override
        {
            static_cast<void>(host);
            if (clamp_top_.has_value() && bounds.top < *clamp_top_)
            {
                const int height { bounds.height() };
                bounds.top = *clamp_top_;
                bounds.bottom = bounds.top + height;
            }
            log("moving " + std::to_string(bounds.left) + " " + std::to_string(bounds.top));
        }

    private:
        std::optional<int> clamp_top_ {};
    };

    // "x,y,w,h[,max]"다. 숫자가 아니면 빈 값이다.
    [[nodiscard]] std::optional<luil::window_placement> parse_placement(const std::u8string_view value)
    {
        std::vector<int> numbers {};
        std::string current {};
        bool maximized { false };
        const std::string all { value.begin(), value.end() };
        for (std::size_t start { 0 }; start <= all.size();)
        {
            const std::size_t comma { std::min(all.find(',', start), all.size()) };
            const std::string part { all.substr(start, comma - start) };
            if (part == "max")
                maximized = true;
            else
            {
                char* end { nullptr };
                const long number { std::strtol(part.c_str(), &end, 10) };
                if (part.empty() || end == nullptr || *end != '\0')
                    return std::nullopt;
                numbers.push_back(static_cast<int>(number));
            }
            start = comma + 1;
        }
        if (numbers.size() != 4)
            return std::nullopt;
        return luil::window_placement { numbers[0], numbers[1], numbers[2], numbers[3], maximized, false };
    }
}

int main(const int argc, const char* const* const argv)
{
    luil::macos::application_config config {};
    config.title = u8"luil tool";
    config.initial_width = 320;
    config.initial_height = 200;
    config.minimum_width = 240;
    config.minimum_height = 160;
    config.borderless = true;
    config.presentation = luil::window_presentation::layered;
    config.corner_radius = 10.0f;
    config.notices_menu_title = u8"Third-Party Notices";
    std::optional<int> clamp_top {};
    tool::tool_options options {};
    for (const std::u8string& argument : luil::macos::command_line_arguments(argc, argv))
    {
        if (argument == u8"--smoke-test")
            config.smoke_test = true;
        else if (argument == u8"--tray")
            options.tray = true;
        else if (argument == u8"--keep-popups")
            options.keep_popups = true;
        else if (argument == u8"--fields")
        {
            options.fields = true;
            config.initial_height = 300;
        }
        else if (argument == u8"--windows")
            options.windows = true;
        else if (argument == u8"--webview")
            options.webview = true;
        else if (argument == u8"--no-standard-menu")
            config.standard_menu_items = false;
        else if (argument.starts_with(u8"--language="))
            luil::set_text_languages(std::vector<std::u8string> { argument.substr(11) });
        else if (argument == u8"--titled")
        {
            config.borderless = false;
            config.corner_radius = 0.0f;
            config.presentation = luil::window_presentation::standard;
        }
        else if (argument == u8"--opaque")
            config.presentation = luil::window_presentation::standard;
        else if (argument == u8"--click-through")
            config.layered_click_through = true;
        else if (argument == u8"--topmost")
            config.topmost = true;
        else if (argument == u8"--all-spaces")
            config.all_spaces = true;
        else if (argument == u8"--accessory")
            config.activation = luil::macos::activation_policy::accessory;
        else if (argument == u8"--active-hover")
            config.inactive_hover = false;
        else if (argument.starts_with(u8"--placement="))
            config.initial_placement = tool::parse_placement(std::u8string_view { argument }.substr(12));
        else if (argument.starts_with(u8"--position="))
            config.initial_position = luil::win32::parse_window_position(std::u8string_view { argument }.substr(11));
        else if (argument.starts_with(u8"--clamp-top="))
            clamp_top = std::atoi(reinterpret_cast<const char*>(argument.c_str()) + 12);
    }

    options.pinned = config.topmost;
    tool::tool_driver driver { options };
    tool::tool_policy policy { options.webview };
    tool::tool_delegate delegate { clamp_top };
    luil::macos::application_environment environment {};
    environment.driver = &driver;
    // 다른 구성은 정책 없이 도는 앱의 모양 그대로 둔다.
    if (options.fields || options.windows || options.webview)
        environment.policy = &policy;
    environment.delegate = &delegate;
    return luil::macos::run_application(config, environment);
}

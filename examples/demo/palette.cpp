#include "demo/palette.h"

#include "luil/ui/command_palette.h"
#include "luil/ui/ui_tree.h"

#include <memory>
#include <string_view>
#include <utility>

namespace demo {
    namespace {
        constexpr float palette_width { 460.0f };
    }

    namespace {
        // 판정용 표와 보이는 표가 같은 목록이고 실행 취소 두 항목의 글과 켜짐만 다르다.
        [[nodiscard]] std::vector<luil::app_command> commands_with(luil::undo_command_state undo)
        {
            std::vector<luil::app_command> commands {};
            for (const navigation_page& page : navigation_pages)
                commands.push_back({ .id = u8"page:" + std::u8string { page.key }, .label = u8"페이지 열기: " + std::u8string { page.label } });
            commands.push_back({ .id = u8"view.sidebar", .label = u8"사이드바 접기·펴기", .shortcut = { luil::key_code::key_b, true } });
            for (luil::app_command& command : luil::make_undo_commands(std::move(undo)))
                commands.push_back(std::move(command));
            return commands;
        }
    }

    std::vector<luil::app_command> palette_commands()
    {
        return commands_with({});
    }

    bool command_palette_host::handle(const luil::app_message& message)
    {
        if (message.get<palette_open_intent>() != nullptr)
        {
            // 열 때마다 빈 질의에서 시작한다 — 지난 질의가 남으면 첫 결과가 엉뚱한 명령이다.
            open_ = true;
            ++focus_revision_;
            query_ = { .edit_revision = query_.edit_revision + 1 };
            composition_.reset();
            return true;
        }
        if (message.get<palette_close_intent>() != nullptr)
        {
            open_ = false;
            return true;
        }
        if (const auto* const edit { message.get<edit_intent>() }; edit != nullptr)
        {
            if (edit->request.target != target_palette)
                return false;
            luil::apply_text_edit(query_, edit->request);
            return true;
        }
        if (const auto* const composition { message.get<composition_intent>() }; composition != nullptr)
        {
            if (composition->event.target != target_palette)
                return false;
            if (composition->event.composing)
                composition_ = composition->event;
            else
                composition_.reset();
            return true;
        }
        return false;
    }

    std::optional<luil::focus_request> command_palette_host::make_focus_request() const
    {
        if (open_ == false || focus_revision_ == 0)
            return std::nullopt;
        // popup은 활성화를 받지 않는 표면이라 초점만 옮긴다. popup이 서는 frame을 기다린다 (timeout).
        return luil::focus_request { .id = focus_revision_, .surface = u8"palette", .target = luil::ui_element_id { luil::ui_element_kind::command_palette_search, u8"palette" } };
    }

    std::vector<luil::ui_popup> command_palette_host::make_popups(
        const float window_width, const float top, const float scale, const luil::undo_command_state& undo, const std::shared_ptr<const luil::ui_style>& style) const
    {
        std::vector<luil::ui_popup> popups {};
        if (open_ == false)
            return popups;

        luil::command_palette_config config {};
        config.owner = u8"palette";
        config.commands = commands_with(undo);
        config.query = luil::make_text_input_view(query_, composition_, target_palette);
        config.placeholder = u8"명령 찾기";
        config.empty_label = u8"일치하는 명령 없음";
        config.run = [](const std::u8string& id) { return luil::make_app_action(palette_run_intent { id }); };
        config.close = luil::make_message_action(palette_close_intent {});

        luil::ui_popup popup {};
        popup.id = u8"palette";
        popup.width = palette_width;
        popup.height = luil::command_palette_height(config, metrics_of(style));
        popup.x = (window_width - palette_width) / 2.0f;
        popup.y = top;
        popup.tree = std::make_shared<const luil::ui_tree>(
            luil::make_arranged_tree(luil::make_command_palette(std::move(config)), { 0.0f, 0.0f, popup.width * scale, popup.height * scale }, scale, {}, style));
        popup.dismiss = [](const luil::popup_dismiss_reason reason) {
            // 검색 중이던 팔레트다 — 창을 옮기거나 잠깐 다른 창을 봐도 남는다.
            if (search_popup_stays(reason))
                return luil::input_action {};
            return luil::make_app_action(palette_close_intent {});
        };
        popups.push_back(std::move(popup));
        return popups;
    }
}

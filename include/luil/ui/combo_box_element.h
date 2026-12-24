#pragma once

#include "luil/app/app_host.h"
#include "luil/ui/dialog_elements.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace luil {
    struct combo_suggestion
    {
        std::u8string key {};
        std::u8string label {};
        bool enabled { true };
    };

    struct combo_suggestion_state
    {
        std::uint64_t token { 0 };
        std::u8string query {};
        std::shared_ptr<const std::vector<combo_suggestion>> items {};
        bool loading { false };
        // 이 질의의 ↑↓·Page 이동으로 고른 키다. 자동 강조는 기록하지 않는다.
        std::optional<std::u8string> manual_highlight {};
        // 앱이 ↑↓·Page 이동을 `record_combo_move`로 적는다는 표시다. `record_combo_move`가 켠다.
        //  - 참이면 받는 중의 Enter는 직접 옮긴 강조만 확정한다. 거짓이면 강조가 누구의 것인지 알 길이 없어 강조된 후보를 확정한다.
        //  - 이동을 적는 앱은 처음부터 참으로 둔다. 첫 이동 전의 자동 강조도 그래야 가려진다.
        bool records_moves { false };
    };

    [[nodiscard]] std::uint64_t begin_combo_query(combo_suggestion_state& state, std::u8string query);
    [[nodiscard]] bool record_combo_move(combo_suggestion_state& state, std::uint64_t token, const std::u8string& key);
    [[nodiscard]] bool accept_combo_suggestions(combo_suggestion_state& state, std::uint64_t token, std::shared_ptr<const std::vector<combo_suggestion>> items);

    struct combo_box_config
    {
        text_input_config input {};
        combo_suggestion_state suggestions {};
        std::u8string highlighted {};
        std::u8string validation_message {};
        bool open { false };
        bool allow_custom { true };
        // 후보 popup 높이의 상한이다 (논리 픽셀). 후보가 적으면 popup은 그 줄 수만큼만 선다.
        float popup_height { 240.0f };
        std::function<input_action(bool)> set_open {};
        std::function<input_action(const std::u8string&)> move {};
        std::function<input_action(const std::u8string&)> select {};
        std::function<input_action(const std::u8string&)> commit {};
        std::function<input_action(const std::u8string&)> invalid {};
        std::function<input_action(std::uint64_t, const std::u8string&)> request_suggestions {};
        ui_action restore {};
        float scroll_offset { 0.0f };
        std::function<input_action(float delta)> scroll {};
        std::function<input_action(float offset)> scroll_to {};
        std::function<bool(const combo_suggestion&, std::u8string_view)> matches {};
        // 후보를 받는 동안 popup에 서는 진행 표시의 접근 이름이다. 화면에는 그리지 않는다. 비면 기본 문구("추천 항목을 불러오는 중")다.
        std::u8string loading_name {};
        // 다 받았는데 후보가 없을 때 popup에 서는 고를 수 없는 줄의 글이다 (`command_palette_config::empty_label`과 같다).
        // 비면 후보를 받은 뒤(`suggestions.items`가 있다)에 기본 문구("결과 없음")를 쓴다.
        std::u8string empty_label {};
        // 거짓이면 그 줄을 세우지 않는다. 후보가 없으면 popup이 서지 않는다.
        bool show_empty_row { true };
    };

    class combo_box_element final : public ui_element
    {
    public:
        // 입력 칸은 같은 kind와 다른 owner다. 기존 text_target_of를 그대로 쓴다.
        combo_box_element(ui_element_id id, text_input_view value, combo_box_config config);
        [[nodiscard]] bool ancestor_keys_connected() const noexcept;
        [[nodiscard]] std::optional<std::vector<input_action>> on_key(const key_pressed_event& event) const;
        // 앱이 편집·IME 표시를 반영한 뒤 그 token의 후보 요청을 만든다.
        [[nodiscard]] std::optional<input_action> suggestion_request(std::uint64_t token) const;
        // 콤보를 배치한 자리에서 후보 popup을 짓는다. popup tree는 콤보를 배치한 스타일을 잇고, 줄 높이는 그 스타일의
        // `controls.row_height`다. 스타일 없이 배치했으면 내장 스타일이다.
        [[nodiscard]] ui_popup suggestion_popup(std::u8string anchor = {}) const;
        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;
        [[nodiscard]] std::optional<text_input_snapshot> text_input() const override;
        [[nodiscard]] std::optional<std::vector<input_action>> access_actions(const access_request& request) const override;

    private:
        text_input_view value_ {};
        combo_box_config config_ {};
        text_input_element* input_ { nullptr };
        ui_element* validation_ { nullptr };
        float scale_ { 1.0f };
        // 배치가 적은, 후보 popup이 따를 줄 높이(논리 픽셀)와 스타일이다.
        float row_height_ { 24.0f };
        std::shared_ptr<const ui_style> style_ {};
        bool keys_connected_ { false };
        std::vector<combo_suggestion> visible_items_ {};
    };
}

#include "win32/uia_provider.h"

#include "luil/ui/accessibility.h"
#include "luil/ui/app_message.h"
#include "luil/ui/button_element.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/check_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/combo_box_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/glyph_element.h"
#include "luil/ui/group_element.h"
#include "luil/ui/image_element.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/label_element.h"
#include "luil/ui/list_element.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/page_transition_element.h"
#include "luil/ui/rating_element.h"
#include "luil/ui/scroll_area_element.h"
#include "luil/ui/slider_element.h"
#include "luil/ui/split_button_element.h"
#include "luil/ui/tab_bar_element.h"
#include "luil/ui/table_element.h"
#include "luil/ui/teaching_tip_element.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/text_input_state.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/virtual_list_element.h"
#include "luil/ui/zoom_view_element.h"
#include "win32/utf8.h"

#include "host/frame_state.h"
#include "luil/ui/ui_inspect.h"
#include "ui/default_text.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"

#include <uiautomation.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {
    // 자식 전부에게 자기 slot을 주는 최소 컨테이너다 (accessibility_tests와 같다).
    class test_panel final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

        void add(std::unique_ptr<ui_element> child)
        {
            add_child(std::move(child));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            for (const std::unique_ptr<ui_element>& child : children())
                child->arrange(context);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    // 창 없이 만든다 — 화면 좌표 변환이 빠질 뿐 경로는 같다
    // (win32_drop_tests의 surface_drop_target과 같은 갈래).
    // 역할 하나만 내주는 element다. 역할 → ControlType 표를 확인한다.
    class role_probe final : public luil::ui_element
    {
    public:
        role_probe(luil::ui_element_id id, const luil::access_role role, const int heading_level = 0)
            : ui_element { std::move(id) }
            , role_ { role }
            , heading_level_ { heading_level }
        {
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] luil::access_info accessibility() const override
        {
            return { .role = role_, .name = u8"probe", .heading_level = heading_level_ };
        }

    private:
        luil::access_role role_ { luil::access_role::none };
        int heading_level_ { 0 };
    };

    class fake_uia_host final : public luil::win32::uia_surface_host
    {
    public:
        std::shared_ptr<const luil::ui_tree> tree {};
        luil::ui_element_id focus {};
        // 실제 표면은 보고용 초점과 날 초점을 따로 답한다. 정하지 않으면 `focus`와 같다.
        std::optional<luil::ui_element_id> action_focus {};
        int content_offset_y { 0 };
        std::optional<luil::rect_f> viewport {};

        [[nodiscard]] luil::ui_element_id accessibility_action_focus() const override
        {
            return action_focus.value_or(focus);
        }

        [[nodiscard]] const luil::ui_tree* accessibility_tree() const noexcept override
        {
            return tree.get();
        }

        [[nodiscard]] HWND accessibility_window() const noexcept override
        {
            return nullptr;
        }

        [[nodiscard]] int accessibility_content_offset_y() const noexcept override
        {
            return content_offset_y;
        }
        [[nodiscard]] std::optional<luil::rect_f> accessibility_viewport() const noexcept override
        {
            return viewport;
        }

        [[nodiscard]] luil::ui_element_id accessibility_focus() const override
        {
            return focus;
        }

        // 실제 표면은 창의 다음 차례로 미뤄 배분한다. test는 받은 것만 적어 둔다.
        void accessibility_dispatch(std::vector<luil::input_action> actions) override
        {
            dispatched.insert(dispatched.end(), std::make_move_iterator(actions.begin()), std::make_move_iterator(actions.end()));
        }

        void accessibility_request_focus(const luil::ui_element_id& id) override
        {
            focus_requested = id;
        }

        void accessibility_clicked(const luil::ui_element_id& id, std::vector<luil::input_action> actions) override
        {
            clicked.push_back(id);
            clicked_action_count += actions.size();
            // 실제 표면은 훅 다음에 낸다. 실행된 것을 보는 test는 어느 길로 갔든 같은 목록을 본다.
            dispatched.insert(dispatched.end(), std::make_move_iterator(actions.begin()), std::make_move_iterator(actions.end()));
        }

        [[nodiscard]] bool accessibility_content_scrollable() const noexcept override
        {
            return content_scrollable;
        }

        void accessibility_reveal(const luil::rect_f& bounds) override
        {
            revealed.push_back(bounds);
        }

        // 텍스트 칸의 편집 파이프라인이다 — test가 값을 미리 꽂는다.
        [[nodiscard]] std::optional<luil::text_input_target> accessibility_text_target(const luil::ui_element_kind kind) const override
        {
            static_cast<void>(kind);
            return text_target;
        }

        void accessibility_text_edit(luil::text_edit_request request) override
        {
            edits.push_back(std::move(request));
        }

        [[nodiscard]] std::optional<RECT> accessibility_text_span(
            const luil::ui_element_id&, const std::u8string_view document, std::size_t, const std::size_t begin, const std::size_t end) const override
        {
            spanned_document = std::u8string { document };
            spanned_begin = begin;
            spanned_end = end;
            return text_span;
        }

        [[nodiscard]] std::optional<std::size_t> accessibility_text_offset(const luil::ui_element_id&, float, float) const override
        {
            return text_offset;
        }

        // 자식 창을 대신하는 요소와 그 창이다 (웹뷰 자리표와 그 접근성 창).
        [[nodiscard]] HWND accessibility_embedded_window(const luil::ui_element& element) const override
        {
            return element.id() == embedding ? embedded_window : nullptr;
        }

        [[nodiscard]] luil::ui_element_id accessibility_window_element(const HWND window) const override
        {
            return window != nullptr && window == embedded_window ? embedding : luil::ui_element_id {};
        }

        luil::ui_element_id embedding {};
        HWND embedded_window { nullptr };
        std::vector<luil::input_action> dispatched {};
        luil::ui_element_id focus_requested {};
        // 정책의 클릭 훅을 부르자고 청한 요소들이다 (`accessibility_clicked`).
        std::vector<luil::ui_element_id> clicked {};
        // 클릭 훅과 함께 실린 액션의 수다. 훅 뒤에 나가도록 input thread로 간다.
        std::size_t clicked_action_count { 0 };
        bool content_scrollable { false };
        std::vector<luil::rect_f> revealed {};
        std::optional<luil::text_input_target> text_target {};
        std::vector<luil::text_edit_request> edits {};
        std::optional<RECT> text_span {};
        std::optional<std::size_t> text_offset {};
        // 구간 질의가 받은 인자다 (같은 문서·같은 구간이 넘어오는지 본다).
        mutable std::u8string spanned_document {};
        mutable std::size_t spanned_begin { 0 };
        mutable std::size_t spanned_end { 0 };
    };

    // 배분이 던지는 표면이다 — COM 경계 가드가 예외를 HRESULT로 바꾸는지 본다.
    class throwing_uia_host final : public luil::win32::uia_surface_host
    {
    public:
        std::shared_ptr<const luil::ui_tree> tree {};
        bool out_of_memory { true };

        [[nodiscard]] const luil::ui_tree* accessibility_tree() const noexcept override
        {
            return tree.get();
        }

        [[nodiscard]] HWND accessibility_window() const noexcept override
        {
            return nullptr;
        }

        [[nodiscard]] luil::ui_element_id accessibility_focus() const override
        {
            return {};
        }

        void accessibility_dispatch(std::vector<luil::input_action>) override
        {
            if (out_of_memory)
                throw std::bad_alloc {};
            throw std::runtime_error { "dispatch" };
        }

        void accessibility_request_focus(const luil::ui_element_id&) override
        {
        }

        [[nodiscard]] std::optional<luil::text_input_target> accessibility_text_target(luil::ui_element_kind) const override
        {
            return std::nullopt;
        }

        void accessibility_text_edit(luil::text_edit_request) override
        {
        }

        [[nodiscard]] std::optional<RECT> accessibility_text_span(const luil::ui_element_id&, std::u8string_view, std::size_t, std::size_t, std::size_t) const override
        {
            return std::nullopt;
        }

        [[nodiscard]] std::optional<std::size_t> accessibility_text_offset(const luil::ui_element_id&, float, float) const override
        {
            return std::nullopt;
        }
    };

    // 실행이 실제로 나갔는지 알아보는 메시지다.
    struct probe_intent
    {
        std::u8string tag {};
    };

    struct probe_delta_intent
    {
        float delta { 0.0f };
    };

    // 절대 값·절대 상태를 나르는 메시지다.
    struct probe_value_intent
    {
        float value { 0.0f };
    };

    struct probe_state_intent
    {
        bool state { false };
    };

    [[nodiscard]] luil::ui_action tagged_action(std::u8string tag)
    {
        return [tag = std::move(tag)](const luil::ui_action_context&) -> std::vector<luil::input_action> { return { luil::make_app_action(probe_intent { tag }) }; };
    }

    // 표면이 받은 액션 하나의 표식이다.
    [[nodiscard]] std::u8string dispatched_tag(const fake_uia_host& host)
    {
        REQUIRE(host.dispatched.size() == 1u);
        const auto* const message { std::get_if<luil::app_message>(&host.dispatched.front()) };
        REQUIRE(message != nullptr);
        const auto* const intent { message->get<probe_intent>() };
        REQUIRE(intent != nullptr);
        return intent->tag;
    }

    [[nodiscard]] float dispatched_value(const fake_uia_host& host)
    {
        REQUIRE(host.dispatched.size() == 1u);
        const auto* const message { std::get_if<luil::app_message>(&host.dispatched.front()) };
        REQUIRE(message != nullptr);
        const auto* const intent { message->get<probe_value_intent>() };
        REQUIRE(intent != nullptr);
        return intent->value;
    }

    constexpr luil::ui_element_kind kind_panel { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_item { luil::application_element_kind(1) };

    // 라벨·막대·글자 버튼이 든 화면 하나다.
    // root panel은 구조라 접히고 셋이 표면 root의 자식으로 승격된다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_page_tree(const float slider_value = 3.0f)
    {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        luil::label_config note {};
        note.text = u8"안내";
        root->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"hint" }, std::move(note)));
        root->add(std::make_unique<luil::slider_element>(luil::ui_element_id { kind_item, u8"volume" }, luil::slider_config { .minimum = 0.0f, .maximum = 10.0f, .value = slider_value }));
        root->add(std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"confirm" }, luil::text_button_config { .text = u8"확인" }));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    }

    // 부모 panel 아래 버튼 하나다. 숨길 때도 **부모만** 숨긴다 — 자식 플래그는
    // 참으로 남는다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_section_tree(const bool section_hidden)
    {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        auto section { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"section" }) };
        auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"child" }, luil::text_button_config { .text = u8"자식" }) };
        button->set_action(luil::ui_trigger::left_click, tagged_action(u8"child"));
        section->add(std::move(button));
        section->set_visible(section_hidden == false);
        root->add(std::move(section));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    }

    [[nodiscard]] std::wstring read_text_property(luil::win32::uia_element_provider& provider, const PROPERTYID property)
    {
        VARIANT value {};
        REQUIRE(provider.GetPropertyValue(property, &value) == S_OK);
        REQUIRE(value.vt == VT_BSTR);
        std::wstring text { value.bstrVal, SysStringLen(value.bstrVal) };
        static_cast<void>(VariantClear(&value));
        return text;
    }

    // "stem" 뒤에 번호를 붙인 owner다 (긴 목록·동적 id test가 쓴다).
    [[nodiscard]] std::u8string numbered_owner(const std::u8string_view stem, const std::size_t number)
    {
        const std::string digits { std::to_string(number) };
        std::u8string owner { stem };
        owner.append(digits.begin(), digits.end());
        return owner;
    }

    // 클라이언트의 자식 훑기다 — 첫(끝) 자식에서 시작해 형제를 잇는다.
    // **끝에 닿지 못하면 그 자리에서 실패한다.** 줄에 같은 id가 둘 서면 "다음"이
    // 제자리로 돌아와 진짜 클라이언트는 영영 답을 받지 못하므로, test는 줄 길이로
    // 발을 묶어 그 자리를 멈춰 세운다.
    [[nodiscard]] std::vector<std::u8string> walk_children(IRawElementProviderFragment& parent, const bool forward, const std::size_t limit = 8u)
    {
        std::vector<std::u8string> owners {};
        IRawElementProviderFragment* step { nullptr };
        REQUIRE(parent.Navigate(forward ? NavigateDirection_FirstChild : NavigateDirection_LastChild, &step) == S_OK);
        while (step != nullptr)
        {
            auto* const child { static_cast<luil::win32::uia_element_provider*>(step) };
            owners.push_back(child->element_id().owner);
            IRawElementProviderFragment* next { nullptr };
            REQUIRE(child->Navigate(forward ? NavigateDirection_NextSibling : NavigateDirection_PreviousSibling, &next) == S_OK);
            child->Release();
            step = next;
            if (owners.size() > limit)
            {
                if (step != nullptr)
                    step->Release();
                break;
            }
        }
        REQUIRE(owners.size() <= limit);
        return owners;
    }

    [[nodiscard]] std::vector<int> runtime_id_of(luil::win32::uia_element_provider& provider)
    {
        SAFEARRAY* array { nullptr };
        REQUIRE(provider.GetRuntimeId(&array) == S_OK);
        REQUIRE(array != nullptr);
        LONG last { -1 };
        REQUIRE(SafeArrayGetUBound(array, 1u, &last) == S_OK);
        std::vector<int> identifiers {};
        for (LONG index { 0 }; index <= last; ++index)
        {
            int value { 0 };
            REQUIRE(SafeArrayGetElement(array, &index, &value) == S_OK);
            identifiers.push_back(value);
        }
        static_cast<void>(SafeArrayDestroy(array));
        REQUIRE(identifiers.size() >= 2u);
        REQUIRE(identifiers.front() == UiaAppendRuntimeId);
        return identifiers;
    }

    // 나간 이벤트를 그대로 적는 mock 창구다.
    // "각 변화에 정확히 한 번, 옳은 낱말로"를 이 기록으로 잰다.
    class recording_event_sink final : public luil::win32::uia_event_sink
    {
    public:
        struct record
        {
            std::u8string kind {};
            // 요소의 owner다. 표면 root면 비어 있다.
            std::u8string owner {};
            PROPERTYID property { 0 };
            double old_number { 0.0 };
            double new_number { 0.0 };
            std::wstring old_text {};
            std::wstring new_text {};
        };

        // 표면 root와 요소 provider를 가른다 (요소 provider만 owner를 안다).
        IRawElementProviderSimple* root { nullptr };
        std::vector<record> records {};

        void focus_changed(luil::win32::uia_element_provider& provider) override
        {
            records.push_back({ .kind = u8"focus", .owner = provider.element_id().owner });
        }

        void invoked(luil::win32::uia_element_provider& provider) override
        {
            records.push_back({ .kind = u8"invoked", .owner = provider.element_id().owner });
        }

        void property_changed(luil::win32::uia_element_provider& provider, const PROPERTYID property, const VARIANT& old_value, const VARIANT& new_value) override
        {
            record entry { .kind = u8"property", .owner = provider.element_id().owner, .property = property };
            const auto capture = [](const VARIANT& value, double& number, std::wstring& text) {
                if (value.vt == VT_I4)
                    number = static_cast<double>(value.lVal);
                else if (value.vt == VT_R8)
                    number = value.dblVal;
                else if (value.vt == VT_BSTR)
                    text.assign(value.bstrVal, SysStringLen(value.bstrVal));
            };
            capture(old_value, entry.old_number, entry.old_text);
            capture(new_value, entry.new_number, entry.new_text);
            records.push_back(std::move(entry));
        }

        void element_selected(luil::win32::uia_element_provider& provider) override
        {
            records.push_back({ .kind = u8"selected", .owner = provider.element_id().owner });
        }

        void element_added_to_selection(luil::win32::uia_element_provider& provider) override
        {
            records.push_back({ .kind = u8"added", .owner = provider.element_id().owner });
        }

        void element_removed_from_selection(luil::win32::uia_element_provider& provider) override
        {
            records.push_back({ .kind = u8"removed", .owner = provider.element_id().owner });
        }

        void selection_invalidated(luil::win32::uia_element_provider& provider) override
        {
            records.push_back({ .kind = u8"invalidated", .owner = provider.element_id().owner });
        }

        void notification(luil::win32::uia_element_provider& provider, const std::u8string_view text) override
        {
            record entry { .kind = u8"notification", .owner = provider.element_id().owner };
            entry.new_text = luil::win32::utf8_to_utf16(text).value.value_or(std::wstring {});
            records.push_back(std::move(entry));
        }

        void text_changed(luil::win32::uia_element_provider& provider) override
        {
            records.push_back({ u8"text", provider.element_id().owner });
        }

        void text_selection_changed(luil::win32::uia_element_provider& provider) override
        {
            records.push_back({ u8"caret", provider.element_id().owner });
        }

        void live_region_changed(luil::win32::uia_element_provider& provider) override
        {
            records.push_back({ .kind = u8"live", .owner = provider.element_id().owner });
        }

        void structure_changed(IRawElementProviderSimple& provider) override
        {
            if (&provider == root)
            {
                records.push_back({ .kind = u8"structure" });
                return;
            }
            records.push_back({ .kind = u8"structure", .owner = static_cast<luil::win32::uia_element_provider&>(provider).element_id().owner });
        }
    };
}

TEST_CASE("A UIA provider answers name and control type from the current tree", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_page_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const button { root->make_element_provider({ kind_item, u8"confirm" }) };

    REQUIRE(read_text_property(*button, UIA_NamePropertyId) == L"확인");
    VARIANT type {};
    REQUIRE(button->GetPropertyValue(UIA_ControlTypePropertyId, &type) == S_OK);
    REQUIRE(type.vt == VT_I4);
    REQUIRE(type.lVal == UIA_ButtonControlTypeId);

    // 자동화 id는 kind:owner다. 앱 kind는 1024부터라 `application_element_kind(1)`은 1025다.
    REQUIRE(read_text_property(*button, UIA_AutomationIdPropertyId) == L"1025:confirm");

    button->Release();
    root->Release();
}

TEST_CASE("A custom tooltip exposes its summary as UIA help independently of its control name", "[win32][uia][tooltip]")
{
    fake_uia_host host {};
    auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"confirm" }, luil::text_button_config { .text = u8"확인" }) };
    button->set_tooltip(u8"이 변경을 저장합니다");
    auto content { std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"description" }, luil::label_config { .text = u8"자세한 도움말" }) };
    button->set_tooltip_content({ .content = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(content), { 0.0f, 0.0f, 120.0f, 24.0f }, 1.0f)) });
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(button), { 0.0f, 0.0f, 80.0f, 30.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const provider { root->make_element_provider({ kind_item, u8"confirm" }) };
    REQUIRE(read_text_property(*provider, UIA_NamePropertyId) == L"확인");
    REQUIRE(read_text_property(*provider, UIA_HelpTextPropertyId) == L"이 변경을 저장합니다");
    REQUIRE(host.tree->find({ kind_item, u8"description" }) == nullptr);

    // 같은 provider도 새 frame에서 지운 설명을 다시 읽는다.
    host.tree = make_page_tree();
    REQUIRE(read_text_property(*provider, UIA_HelpTextPropertyId).empty());
    provider->Release();
    root->Release();
}
TEST_CASE("A heading is a text that answers its UIA heading level", "[win32][uia]")
{
    const auto make_tree = [](const luil::access_role role, const int level) {
        return std::make_shared<const luil::ui_tree>(
            luil::make_arranged_tree(std::make_unique<role_probe>(luil::ui_element_id { kind_item, u8"probe" }, role, level), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f)
        );
    };
    struct expected_level
    {
        luil::access_role role { luil::access_role::heading };
        int level { 0 };
        // 비면 답하지 않는다.
        std::optional<long> heading {};
    };
    const std::vector<expected_level> expected {
        { luil::access_role::heading, 1, HeadingLevel1 },
        { luil::access_role::heading, 6, HeadingLevel6 },
        // 적지 않았거나 범위 밖인 수준도 제목 이동에서 빠지지 않는다.
        { luil::access_role::heading, 0, HeadingLevel1 },
        { luil::access_role::heading, 12, HeadingLevel9 },
        { luil::access_role::static_text, 2, std::nullopt },
    };
    for (const expected_level& entry : expected)
    {
        CAPTURE(entry.level);
        fake_uia_host host {};
        host.tree = make_tree(entry.role, entry.level);
        auto* const root { new luil::win32::uia_root_provider { host } };
        auto* const probe { root->make_element_provider({ kind_item, u8"probe" }) };
        VARIANT type {};
        REQUIRE(probe->GetPropertyValue(UIA_ControlTypePropertyId, &type) == S_OK);
        REQUIRE(type.lVal == UIA_TextControlTypeId);
        VARIANT heading {};
        REQUIRE(probe->GetPropertyValue(UIA_HeadingLevelPropertyId, &heading) == S_OK);
        REQUIRE(heading.vt == (entry.heading.has_value() ? VT_I4 : VT_EMPTY));
        if (entry.heading.has_value())
            REQUIRE(heading.lVal == *entry.heading);
        probe->Release();
        root->Release();
    }

    // 같은 제목의 수준만 바뀌면 그 속성 하나를 알린다.
    fake_uia_host host {};
    host.tree = make_tree(luil::access_role::heading, 2);
    const luil::access_snapshot before { luil::make_access_snapshot(*host.tree) };
    auto* const root { new luil::win32::uia_root_provider { host } };
    recording_event_sink sink {};
    sink.root = static_cast<IRawElementProviderSimple*>(root);
    root->set_event_sink_for_test(sink);
    host.tree = make_tree(luil::access_role::heading, 3);
    root->announce_changes(luil::diff_access_snapshots(before, luil::make_access_snapshot(*host.tree)));
    REQUIRE(sink.records.size() == 1u);
    REQUIRE(sink.records[0].property == UIA_HeadingLevelPropertyId);
    REQUIRE(sink.records[0].old_number == static_cast<double>(HeadingLevel2));
    REQUIRE(sink.records[0].new_number == static_cast<double>(HeadingLevel3));
    root->Release();
}

TEST_CASE("Tree, table, toolbar, separator and status bar roles map to their UIA control types", "[win32][uia]")
{
    struct expected_type
    {
        luil::access_role role { luil::access_role::none };
        long control_type { 0 };
    };
    const std::vector<expected_type> expected {
        { luil::access_role::tree, UIA_TreeControlTypeId },
        { luil::access_role::tree_item, UIA_TreeItemControlTypeId },
        { luil::access_role::table, UIA_DataGridControlTypeId },
        { luil::access_role::data_item, UIA_DataItemControlTypeId },
        { luil::access_role::header_item, UIA_HeaderItemControlTypeId },
        { luil::access_role::tool_bar, UIA_ToolBarControlTypeId },
        { luil::access_role::separator, UIA_SeparatorControlTypeId },
        { luil::access_role::status_bar, UIA_StatusBarControlTypeId },
        { luil::access_role::navigation, UIA_GroupControlTypeId },
    };
    for (const expected_type& entry : expected)
    {
        fake_uia_host host {};
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add(std::make_unique<role_probe>(luil::ui_element_id { kind_item, u8"probe" }, entry.role));
        host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
        auto* const root_provider { new luil::win32::uia_root_provider { host } };
        luil::win32::uia_element_provider* const probe { root_provider->make_element_provider({ kind_item, u8"probe" }) };
        VARIANT type {};
        REQUIRE(probe->GetPropertyValue(UIA_ControlTypePropertyId, &type) == S_OK);
        REQUIRE(type.vt == VT_I4);
        REQUIRE(type.lVal == entry.control_type);
        // 이동 길잡이만 navigation 랜드마크를 단다. 나머지는 랜드마크가 없다.
        VARIANT landmark {};
        REQUIRE(probe->GetPropertyValue(UIA_LandmarkTypePropertyId, &landmark) == S_OK);
        if (entry.role == luil::access_role::navigation)
        {
            REQUIRE(landmark.vt == VT_I4);
            REQUIRE(landmark.lVal == UIA_NavigationLandmarkTypeId);
        }
        else
            REQUIRE(landmark.vt == VT_EMPTY);
        probe->Release();
        root_provider->Release();
    }
}

TEST_CASE("UIA navigation walks the collapsed access tree", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_page_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };

    // 구조인 root panel은 접혀 라벨이 첫 자식으로 승격된다.
    IRawElementProviderFragment* first { nullptr };
    REQUIRE(root->Navigate(NavigateDirection_FirstChild, &first) == S_OK);
    REQUIRE(first != nullptr);
    auto* const label { static_cast<luil::win32::uia_element_provider*>(first) };
    REQUIRE(label->element_id().owner == u8"hint");

    IRawElementProviderFragment* second { nullptr };
    REQUIRE(label->Navigate(NavigateDirection_NextSibling, &second) == S_OK);
    REQUIRE(second != nullptr);
    auto* const slider { static_cast<luil::win32::uia_element_provider*>(second) };
    REQUIRE(slider->element_id().owner == u8"volume");

    // 감싸는 접근 요소가 없으면 부모는 표면 root다.
    IRawElementProviderFragment* parent { nullptr };
    REQUIRE(label->Navigate(NavigateDirection_Parent, &parent) == S_OK);
    REQUIRE(parent == static_cast<IRawElementProviderFragment*>(root));
    parent->Release();

    IRawElementProviderFragment* last { nullptr };
    REQUIRE(root->Navigate(NavigateDirection_LastChild, &last) == S_OK);
    REQUIRE(last != nullptr);
    REQUIRE(static_cast<luil::win32::uia_element_provider*>(last)->element_id().owner == u8"confirm");

    last->Release();
    slider->Release();
    label->Release();
    root->Release();
}

TEST_CASE("UIA child enumeration ends when one id stands twice", "[win32][uia]")
{
    // 같은 종류·이름의 id가 한 화면에 둘 서면 형제 줄의 "id → 자리"가 앞의 것을
    // 가리켜 "다음"이 제자리로 돌아온다 — 클라이언트의 자식 훑기가 끝나지 못하던
    // 자리다. 줄에는 id의 임자만 서고, 뒤의 것은 구조처럼 접힌다.
    auto body { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"body" }) };
    body->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"alpha" }, luil::label_config { .text = u8"앞" }));
    body->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"twin" }, luil::label_config { .text = u8"쌍 앞" }));
    body->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"beta" }, luil::label_config { .text = u8"뒤" }));
    body->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"twin" }, luil::label_config { .text = u8"쌍 뒤" }));
    luil::group_config section { .owner = u8"advanced", .title = u8"고급", .content_height = 40.0f };
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    page->add(std::make_unique<luil::group_element>(std::move(section), std::move(body)));

    fake_uia_host host {};
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const group { root->make_element_provider({ luil::ui_element_kind::group, u8"advanced" }) };

    const std::vector<std::u8string> expected { u8"advanced", u8"alpha", u8"twin", u8"beta" };
    REQUIRE(walk_children(*group, true) == expected);
    // 뒤에서 앞으로 훑어도 같은 줄이다 — 네 방향이 한 줄을 읽는다.
    const std::vector<std::u8string> backward { walk_children(*group, false) };
    REQUIRE(std::vector<std::u8string> { backward.rbegin(), backward.rend() } == expected);

    group->Release();
    root->Release();
}

TEST_CASE("A display-only slider serves the range value pattern read-only", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_page_tree(3.0f);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const slider { root->make_element_provider({ kind_item, u8"volume" }) };

    IUnknown* pattern { nullptr };
    REQUIRE(slider->GetPatternProvider(UIA_RangeValuePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    IRangeValueProvider* range { nullptr };
    REQUIRE(pattern->QueryInterface(__uuidof(IRangeValueProvider), reinterpret_cast<void**>(&range)) == S_OK);

    double value { -1.0 };
    REQUIRE(range->get_Value(&value) == S_OK);
    REQUIRE(value == 3.0);
    REQUIRE(range->get_Minimum(&value) == S_OK);
    REQUIRE(value == 0.0);
    REQUIRE(range->get_Maximum(&value) == S_OK);
    REQUIRE(value == 10.0);
    BOOL read_only { FALSE };
    REQUIRE(range->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == TRUE);
    // 값을 받을 factory가 없는 막대다 — UIA의 낱말로는 접근 거부다.
    REQUIRE(range->SetValue(5.0) == E_ACCESSDENIED);
    range->Release();
    pattern->Release();

    // 범위가 없는 요소에는 패턴도 없다.
    luil::win32::uia_element_provider* const label { root->make_element_provider({ kind_item, u8"hint" }) };
    IUnknown* none { nullptr };
    REQUIRE(label->GetPatternProvider(UIA_RangeValuePatternId, &none) == S_OK);
    REQUIRE(none == nullptr);

    label->Release();
    slider->Release();
    root->Release();
}

TEST_CASE("A toggle control serves its state", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    page->add(std::make_unique<luil::check_element>(luil::check_config {
        .owner = u8"alerts",
        .label = u8"알림",
        .checked = true,
        .toggle = [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; },
    }));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const box { root->make_element_provider({ luil::ui_element_kind::check, u8"alerts" }) };

    IUnknown* pattern { nullptr };
    REQUIRE(box->GetPatternProvider(UIA_TogglePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    IToggleProvider* toggle { nullptr };
    REQUIRE(pattern->QueryInterface(__uuidof(IToggleProvider), reinterpret_cast<void**>(&toggle)) == S_OK);
    ToggleState state { ToggleState_Indeterminate };
    REQUIRE(toggle->get_ToggleState(&state) == S_OK);
    REQUIRE(state == ToggleState_On);

    toggle->Release();
    pattern->Release();
    box->Release();
    root->Release();
}

TEST_CASE("A mixed checkbox serves the indeterminate toggle state", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    page->add(std::make_unique<luil::check_element>(luil::check_config {
        .owner = u8"folder",
        .label = u8"src",
        .checked = false,
        .mixed = true,
        .toggle = [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; },
    }));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const box { root->make_element_provider({ luil::ui_element_kind::check, u8"folder" }) };

    IUnknown* pattern { nullptr };
    REQUIRE(box->GetPatternProvider(UIA_TogglePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    IToggleProvider* toggle { nullptr };
    REQUIRE(pattern->QueryInterface(__uuidof(IToggleProvider), reinterpret_cast<void**>(&toggle)) == S_OK);
    ToggleState state { ToggleState_On };
    REQUIRE(toggle->get_ToggleState(&state) == S_OK);
    REQUIRE(state == ToggleState_Indeterminate);

    toggle->Release();
    pattern->Release();
    box->Release();
    root->Release();
}

TEST_CASE("Invoking through UIA runs the element's click", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"confirm" }, luil::text_button_config { .text = u8"확인" }) };
    button->set_action(luil::ui_trigger::left_click, tagged_action(u8"confirm"));
    page->add(std::move(button));
    auto quiet { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"off" }, luil::text_button_config { .text = u8"꺼짐" }) };
    quiet->set_action(luil::ui_trigger::left_click, tagged_action(u8"off"));
    quiet->set_enabled(false);
    page->add(std::move(quiet));
    page->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"hint" }, luil::label_config { .text = u8"안내" }));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    luil::win32::uia_element_provider* const confirm { root->make_element_provider({ kind_item, u8"confirm" }) };
    IUnknown* pattern { nullptr };
    REQUIRE(confirm->GetPatternProvider(UIA_InvokePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    IInvokeProvider* invoke { nullptr };
    REQUIRE(pattern->QueryInterface(__uuidof(IInvokeProvider), reinterpret_cast<void**>(&invoke)) == S_OK);
    REQUIRE(invoke->Invoke() == S_OK);
    // 실행은 tree에 이미 있던 그 액션이다.
    REQUIRE(dispatched_tag(host) == u8"confirm");
    invoke->Release();
    pattern->Release();

    // 비활성은 지금 할 수 없는 일이다.
    host.dispatched.clear();
    luil::win32::uia_element_provider* const off { root->make_element_provider({ kind_item, u8"off" }) };
    REQUIRE(off->Invoke() == static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED));
    REQUIRE(host.dispatched.empty());

    // 누를 자리가 아니면 패턴도 실행도 없다.
    luil::win32::uia_element_provider* const hint { root->make_element_provider({ kind_item, u8"hint" }) };
    IUnknown* none { nullptr };
    REQUIRE(hint->GetPatternProvider(UIA_InvokePatternId, &none) == S_OK);
    REQUIRE(none == nullptr);
    REQUIRE(hint->Invoke() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION));

    hint->Release();
    off->Release();
    confirm->Release();
    root->Release();
}

TEST_CASE("Invoking through UIA carries the keyboard focus, not the focus reported to clients", "[win32][uia][action-origin]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"delete" }, luil::text_button_config { .text = u8"삭제" }) };
    button->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context& context) -> std::vector<luil::input_action> {
        return { luil::make_app_action(probe_intent { context.focused.owner }) };
    });
    page->add(std::move(button));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const target { root->make_element_provider({ kind_item, u8"delete" }) };

    // 초점이 접근 tree에 없는 구조 요소에 서면 클라이언트에게는 초점이 없다고 답한다. 명령은 그래도 그 초점을 받는다.
    host.focus = {};
    host.action_focus = luil::ui_element_id { kind_panel, u8"root" };
    REQUIRE(target->Invoke() == S_OK);
    REQUIRE(dispatched_tag(host) == u8"root");

    target->Release();
    root->Release();
}

TEST_CASE("A control with state serves that state's pattern, not Invoke", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    page->add(std::make_unique<luil::check_element>(luil::check_config { .owner = u8"alerts", .label = u8"알림", .toggle = tagged_action(u8"alerts") }));
    page->add(std::make_unique<luil::text_input_element>(luil::ui_element_id { kind_item, u8"note" }, luil::text_input_view {}, luil::text_input_config { .placeholder = u8"메모" }));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    // 체크박스가 Invoke와 Toggle을 함께 내걸면 어느 쪽으로 눌러야 하는지 모른다.
    luil::win32::uia_element_provider* const box { root->make_element_provider({ luil::ui_element_kind::check, u8"alerts" }) };
    IUnknown* none { nullptr };
    REQUIRE(box->GetPatternProvider(UIA_InvokePatternId, &none) == S_OK);
    REQUIRE(none == nullptr);
    REQUIRE(box->Toggle() == S_OK);
    REQUIRE(dispatched_tag(host) == u8"alerts");

    // 텍스트 칸은 **hit를 흡수하려고** 빈 클릭 액션을 든다 — 누를 수 있다고
    // 내걸면 S_OK로 아무 일도 하지 않는 거짓말이 된다.
    luil::win32::uia_element_provider* const note { root->make_element_provider({ kind_item, u8"note" }) };
    REQUIRE(note->GetPatternProvider(UIA_InvokePatternId, &none) == S_OK);
    REQUIRE(none == nullptr);
    // 편집 대상이 이어지지 않은 칸은 읽기 전용이다 (이 host는 대상을 답하지 않는다).
    BOOL read_only { FALSE };
    REQUIRE(note->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == TRUE);
    REQUIRE(note->SetValue(L"메모") == E_ACCESSDENIED);

    note->Release();
    box->Release();
    root->Release();
}

TEST_CASE("Selecting through UIA leaves an already selected item alone", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    page->add(
        std::make_unique<luil::check_element>(luil::check_config { .owner = u8"latte", .style = luil::check_style::radio, .label = u8"라떼", .checked = true, .toggle = tagged_action(u8"latte") }));
    page->add(std::make_unique<luil::check_element>(luil::check_config { .owner = u8"mocha", .style = luil::check_style::radio, .label = u8"모카", .toggle = tagged_action(u8"mocha") }));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    // 라디오는 Toggle이 아니라 SelectionItem이다.
    luil::win32::uia_element_provider* const latte { root->make_element_provider({ luil::ui_element_kind::check, u8"latte" }) };
    IUnknown* none { nullptr };
    REQUIRE(latte->GetPatternProvider(UIA_TogglePatternId, &none) == S_OK);
    REQUIRE(none == nullptr);
    IUnknown* pattern { nullptr };
    REQUIRE(latte->GetPatternProvider(UIA_SelectionItemPatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    pattern->Release();

    // 이미 골라진 것을 다시 고르면 아무 메시지도 나가지 않는다 (클릭은 뒤집기다).
    REQUIRE(latte->Select() == S_OK);
    REQUIRE(host.dispatched.empty());
    // 하나뿐인 선택이라 더하기는 이미 골라진 것에만 뜻이 통하고 빼기는 무효다.
    REQUIRE(latte->AddToSelection() == S_OK);
    REQUIRE(latte->RemoveFromSelection() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION));

    luil::win32::uia_element_provider* const mocha { root->make_element_provider({ luil::ui_element_kind::check, u8"mocha" }) };
    REQUIRE(mocha->Select() == S_OK);
    REQUIRE(dispatched_tag(host) == u8"mocha");
    REQUIRE(mocha->AddToSelection() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION));

    mocha->Release();
    latte->Release();
    root->Release();
}

TEST_CASE("A selection container completes the SelectionItem contract", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    page->add(std::make_unique<luil::choice_group_element>(luil::choice_group_config {
        .owner = u8"coffee",
        .items = { { u8"latte", u8"라떼" }, { u8"mocha", u8"모카" } },
        .selected = u8"latte",
        .select = [](const std::u8string&) { return luil::input_action {}; },
    }));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    // 선택 항목이 반환한 container는 Selection 패턴을 제공해야 한다.
    // 그래야 클라이언트가 선택 목록과 선택 정책을 조회할 수 있다.
    luil::win32::uia_element_provider* const latte { root->make_element_provider({ luil::ui_element_kind::choice, u8"latte" }) };
    IRawElementProviderSimple* container_simple { nullptr };
    REQUIRE(latte->get_SelectionContainer(&container_simple) == S_OK);
    REQUIRE(container_simple != nullptr);
    IUnknown* pattern { nullptr };
    REQUIRE(container_simple->GetPatternProvider(UIA_SelectionPatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    ISelectionProvider* selection { nullptr };
    REQUIRE(pattern->QueryInterface(__uuidof(ISelectionProvider), reinterpret_cast<void**>(&selection)) == S_OK);

    // 선택 목록은 골라진 항목 하나다.
    SAFEARRAY* array { nullptr };
    REQUIRE(selection->GetSelection(&array) == S_OK);
    REQUIRE(array != nullptr);
    LONG lower { 0 };
    LONG upper { -1 };
    REQUIRE(SafeArrayGetLBound(array, 1, &lower) == S_OK);
    REQUIRE(SafeArrayGetUBound(array, 1, &upper) == S_OK);
    REQUIRE(upper - lower + 1 == 1);
    IUnknown* item { nullptr };
    REQUIRE(SafeArrayGetElement(array, &lower, &item) == S_OK);
    REQUIRE(item != nullptr);
    // 항목 provider로 돌아온다 — 골라진 그 라디오다.
    REQUIRE(static_cast<luil::win32::uia_element_provider*>(static_cast<IRawElementProviderSimple*>(item))->element_id().owner == u8"latte");
    item->Release();
    static_cast<void>(SafeArrayDestroy(array));

    // 이 저장소의 선택은 하나뿐이고, 하나가 골라져 있으면 비울 수 없다.
    BOOL multiple { TRUE };
    REQUIRE(selection->get_CanSelectMultiple(&multiple) == S_OK);
    REQUIRE(multiple == FALSE);
    BOOL required { FALSE };
    REQUIRE(selection->get_IsSelectionRequired(&required) == S_OK);
    REQUIRE(required == TRUE);

    selection->Release();
    pattern->Release();
    container_simple->Release();
    latte->Release();
    root->Release();
}

TEST_CASE("A lone radio has no selection container and a list starts unselected", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    page->add(
        std::make_unique<luil::check_element>(luil::check_config { .owner = u8"pick", .style = luil::check_style::radio, .label = u8"하나", .checked = true, .toggle = tagged_action(u8"pick") }));
    luil::list_config files {};
    files.owner = u8"files";
    files.items = { { .key = u8"a", .label = u8"가" } };
    files.select = [](const std::u8string&) { return luil::input_action {}; };
    page->add(std::make_unique<luil::list_element>(std::move(files)));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    // 묶음 밖의 라디오는 container가 없다 (빈 답 — 패턴 없는 부모를 지어내지 않는다).
    luil::win32::uia_element_provider* const lone { root->make_element_provider({ luil::ui_element_kind::check, u8"pick" }) };
    IRawElementProviderSimple* container_simple { nullptr };
    REQUIRE(lone->get_SelectionContainer(&container_simple) == S_OK);
    REQUIRE(container_simple == nullptr);

    // 아직 아무것도 고르지 않은 목록은 선택이 비어 있고, 비어 있는 동안은
    // 골라야 하는 묶음이 아니다.
    luil::win32::uia_element_provider* const list { root->make_element_provider({ luil::ui_element_kind::list, u8"files" }) };
    SAFEARRAY* array { nullptr };
    REQUIRE(list->GetSelection(&array) == S_OK);
    REQUIRE(array != nullptr);
    LONG lower { 0 };
    LONG upper { -1 };
    REQUIRE(SafeArrayGetLBound(array, 1, &lower) == S_OK);
    REQUIRE(SafeArrayGetUBound(array, 1, &upper) == S_OK);
    REQUIRE(upper - lower + 1 == 0);
    static_cast<void>(SafeArrayDestroy(array));
    BOOL required { TRUE };
    REQUIRE(list->get_IsSelectionRequired(&required) == S_OK);
    REQUIRE(required == FALSE);

    // 항목이 아닌 요소는 Selection 패턴도 조회도 서지 않는다.
    luil::win32::uia_element_provider* const row { root->make_element_provider({ luil::ui_element_kind::list_row, u8"a" }) };
    IUnknown* none { nullptr };
    REQUIRE(row->GetPatternProvider(UIA_SelectionPatternId, &none) == S_OK);
    REQUIRE(none == nullptr);
    REQUIRE(row->GetSelection(&array) == static_cast<HRESULT>(UIA_E_INVALIDOPERATION));

    row->Release();
    list->Release();
    lone->Release();
    root->Release();
}

TEST_CASE("Expanding through UIA carries the target state, and the open group stays put", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    luil::group_config advanced { .owner = u8"advanced", .title = u8"고급", .toggle = tagged_action(u8"advanced") };
    advanced.set_collapsed = [](const bool collapsed) { return luil::make_app_action(probe_state_intent { collapsed }); };
    page->add(std::make_unique<luil::group_element>(std::move(advanced)));
    page->add(std::make_unique<luil::group_element>(luil::group_config { .owner = u8"legacy", .title = u8"옛", .toggle = tagged_action(u8"legacy") }));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const group { root->make_element_provider({ luil::ui_element_kind::group, u8"advanced" }) };

    ExpandCollapseState state { ExpandCollapseState_Collapsed };
    REQUIRE(group->get_ExpandCollapseState(&state) == S_OK);
    REQUIRE(state == ExpandCollapseState_Expanded);
    // Expand는 "펼쳐진 상태로 만들라"이지 "펼침을 뒤집으라"가 아니다.
    REQUIRE(group->Expand() == S_OK);
    REQUIRE(host.dispatched.empty());
    // 접기는 목표 상태를 실은 절대 메시지다. 다음 frame 전에 같은 명령이 또 와도
    // 같은 상태가 실릴 뿐, 토글이 겹쳐 도로 펼쳐지지 않는다.
    REQUIRE(group->Collapse() == S_OK);
    REQUIRE(group->Collapse() == S_OK);
    REQUIRE(host.dispatched.size() == 2u);
    for (const luil::input_action& action : host.dispatched)
    {
        const auto* const message { std::get_if<luil::app_message>(&action) };
        REQUIRE(message != nullptr);
        const auto* const intent { message->get<probe_state_intent>() };
        REQUIRE(intent != nullptr);
        REQUIRE(intent->state == true);
    }

    // 절대 메시지가 없는 그룹은 상태 읽기만 서고 쓰기는 거절된다 — 토글 클릭으로
    // 물러서면 그것이 곧 겹쳐 뒤집히는 길이다.
    host.dispatched.clear();
    luil::win32::uia_element_provider* const legacy { root->make_element_provider({ luil::ui_element_kind::group, u8"legacy" }) };
    REQUIRE(legacy->get_ExpandCollapseState(&state) == S_OK);
    REQUIRE(legacy->Collapse() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION));
    REQUIRE(host.dispatched.empty());

    // 초점이 서는 제목 줄도 ExpandCollapse로 상태를 읽히고 접는다. 상태를 든 것이라 Invoke는 없다.
    luil::win32::uia_element_provider* const header { root->make_element_provider({ luil::ui_element_kind::group_header, u8"advanced" }) };
    REQUIRE(header->get_ExpandCollapseState(&state) == S_OK);
    REQUIRE(state == ExpandCollapseState_Expanded);
    IUnknown* pattern { nullptr };
    REQUIRE(header->GetPatternProvider(UIA_InvokePatternId, &pattern) == S_OK);
    REQUIRE(pattern == nullptr);
    REQUIRE(header->Collapse() == S_OK);
    REQUIRE(host.dispatched.size() == 1u);
    // 절대 메시지가 없는 제목 줄은 지금처럼 누르는 단추다.
    host.dispatched.clear();
    luil::win32::uia_element_provider* const plain { root->make_element_provider({ luil::ui_element_kind::group_header, u8"legacy" }) };
    REQUIRE(plain->GetPatternProvider(UIA_ExpandCollapsePatternId, &pattern) == S_OK);
    REQUIRE(pattern == nullptr);
    REQUIRE(plain->Invoke() == S_OK);
    REQUIRE(dispatched_tag(host) == u8"legacy");

    plain->Release();
    header->Release();
    legacy->Release();
    group->Release();
    root->Release();
}

TEST_CASE("A pressable image and glyph are Buttons that serve Invoke", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    const std::vector<std::uint8_t> pixels(4, 255);
    auto image { std::make_unique<luil::image_element>(luil::ui_element_id { kind_item, u8"picture" }, luil::image_config { .image = luil::make_rgba_image(1, 1, pixels), .description = u8"홈" }) };
    image->set_action(luil::ui_trigger::left_click, tagged_action(u8"home"));
    page->add(std::move(image));
    auto glyph { std::make_unique<luil::glyph_element>(luil::ui_element_id { kind_item, u8"add" }, luil::glyph_config { .glyph = U'+' }) };
    glyph->set_access_name(u8"추가");
    glyph->set_action(luil::ui_trigger::left_click, tagged_action(u8"add"));
    page->add(std::move(glyph));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 100.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    for (const std::u8string_view owner : { std::u8string_view { u8"picture" }, std::u8string_view { u8"add" } })
    {
        luil::win32::uia_element_provider* const button { root->make_element_provider({ kind_item, std::u8string { owner } }) };
        VARIANT type {};
        REQUIRE(button->GetPropertyValue(UIA_ControlTypePropertyId, &type) == S_OK);
        REQUIRE(type.lVal == UIA_ButtonControlTypeId);
        IUnknown* pattern { nullptr };
        REQUIRE(button->GetPatternProvider(UIA_InvokePatternId, &pattern) == S_OK);
        REQUIRE(pattern != nullptr);
        pattern->Release();
        host.dispatched.clear();
        REQUIRE(button->Invoke() == S_OK);
        REQUIRE(dispatched_tag(host) == (owner == u8"picture" ? std::u8string { u8"home" } : std::u8string { u8"add" }));
        button->Release();
    }
    root->Release();
}

TEST_CASE("An info bar is Text with its name and its two buttons serve Invoke", "[win32][uia][info-bar]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    luil::info_bar_config config {};
    config.owner = u8"sync";
    config.severity = luil::ui_severity::warning;
    config.title = u8"동기화가 늦습니다";
    config.message = u8"잠시 뒤 다시 시도합니다.";
    config.action_label = u8"지금 시도";
    config.action = tagged_action(u8"retry");
    config.close = tagged_action(u8"dismiss");
    page->add(std::make_unique<luil::info_bar_element>(std::move(config)));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 600.0f, 60.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const bar { root->make_element_provider({ luil::ui_element_kind::info_bar, u8"sync" }) };
    luil::win32::uia_element_provider* const action { root->make_element_provider({ luil::ui_element_kind::info_bar_action, u8"sync" }) };
    luil::win32::uia_element_provider* const close { root->make_element_provider({ luil::ui_element_kind::info_bar_close, u8"sync" }) };

    // 막대는 alert 역할이라 Text로 선다. 이름이 심각도 낱말, 제목, 본문이다.
    REQUIRE(read_text_property(*bar, UIA_NamePropertyId) == L"경고 동기화가 늦습니다 잠시 뒤 다시 시도합니다.");
    VARIANT type {};
    REQUIRE(bar->GetPropertyValue(UIA_ControlTypePropertyId, &type) == S_OK);
    REQUIRE(type.lVal == UIA_TextControlTypeId);
    // 막대는 누를 자리가 아니다.
    IUnknown* pattern { nullptr };
    REQUIRE(bar->GetPatternProvider(UIA_InvokePatternId, &pattern) == S_OK);
    REQUIRE(pattern == nullptr);

    // 두 단추는 Button이고 Invoke가 앱의 액션을 그대로 낸다.
    REQUIRE(read_text_property(*action, UIA_NamePropertyId) == L"지금 시도");
    REQUIRE(read_text_property(*close, UIA_NamePropertyId) == L"닫기");
    for (luil::win32::uia_element_provider* const button : { action, close })
    {
        VARIANT button_type {};
        REQUIRE(button->GetPropertyValue(UIA_ControlTypePropertyId, &button_type) == S_OK);
        REQUIRE(button_type.lVal == UIA_ButtonControlTypeId);
    }
    REQUIRE(action->Invoke() == S_OK);
    REQUIRE(dispatched_tag(host) == u8"retry");
    host.dispatched.clear();
    REQUIRE(close->Invoke() == S_OK);
    REQUIRE(dispatched_tag(host) == u8"dismiss");

    close->Release();
    action->Release();
    bar->Release();
    root->Release();
}

TEST_CASE("A split button serves Invoke on its body and ExpandCollapse on its arrow", "[win32][uia][split-button]")
{
    for (const bool open : { false, true })
    {
        CAPTURE(open);
        fake_uia_host host {};
        auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        luil::split_button_config config {};
        config.owner = u8"save";
        config.look.text = u8"저장";
        config.invoke = tagged_action(u8"save");
        config.open = open;
        config.set_open = [](const bool target) { return luil::make_app_action(probe_state_intent { target }); };
        page->add(std::make_unique<luil::split_button_element>(std::move(config)));
        host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 28.0f }, 1.0f));
        auto* const root { new luil::win32::uia_root_provider { host } };
        luil::win32::uia_element_provider* const body { root->make_element_provider({ luil::ui_element_kind::split_button_body, u8"save" }) };
        luil::win32::uia_element_provider* const arrow { root->make_element_provider({ luil::ui_element_kind::split_button_arrow, u8"save" }) };

        // 본체는 Invoke만 내건다.
        IUnknown* pattern { nullptr };
        REQUIRE(body->GetPatternProvider(UIA_InvokePatternId, &pattern) == S_OK);
        REQUIRE(pattern != nullptr);
        pattern->Release();
        pattern = nullptr;
        REQUIRE(body->GetPatternProvider(UIA_ExpandCollapsePatternId, &pattern) == S_OK);
        REQUIRE(pattern == nullptr);
        REQUIRE(body->Invoke() == S_OK);
        REQUIRE(dispatched_tag(host) == u8"save");

        // 화살표는 ExpandCollapse만 내건다. 한 노드에 둘을 함께 달 수 없다.
        host.dispatched.clear();
        REQUIRE(arrow->GetPatternProvider(UIA_InvokePatternId, &pattern) == S_OK);
        REQUIRE(pattern == nullptr);
        REQUIRE(arrow->GetPatternProvider(UIA_ExpandCollapsePatternId, &pattern) == S_OK);
        REQUIRE(pattern != nullptr);
        pattern->Release();
        ExpandCollapseState state { ExpandCollapseState_Collapsed };
        REQUIRE(arrow->get_ExpandCollapseState(&state) == S_OK);
        REQUIRE(state == (open ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed));

        // Expand는 "펼쳐진 상태로 만들라"이고 이미 그 상태면 할 일이 없다. 아니면 목표 상태를 실은 절대 메시지다.
        REQUIRE(arrow->Expand() == S_OK);
        REQUIRE(host.dispatched.size() == (open ? 0u : 1u));
        if (open == false)
        {
            const auto* const message { std::get_if<luil::app_message>(&host.dispatched.front()) };
            REQUIRE(message != nullptr);
            REQUIRE(message->get<probe_state_intent>() != nullptr);
            REQUIRE(message->get<probe_state_intent>()->state == true);
        }
        host.dispatched.clear();
        REQUIRE(arrow->Collapse() == S_OK);
        REQUIRE(host.dispatched.size() == (open ? 1u : 0u));
        if (open)
        {
            const auto* const message { std::get_if<luil::app_message>(&host.dispatched.front()) };
            REQUIRE(message != nullptr);
            REQUIRE(message->get<probe_state_intent>() != nullptr);
            REQUIRE(message->get<probe_state_intent>()->state == false);
        }

        arrow->Release();
        body->Release();
        root->Release();
    }
}

TEST_CASE("Setting a slider value through UIA carries the absolute target", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    luil::slider_config volume {};
    volume.maximum = 10.0f;
    volume.value = 3.0f;
    volume.change = [](const float delta) { return luil::make_app_action(probe_delta_intent { delta }); };
    volume.change_to = [](const float value) { return luil::make_app_action(probe_value_intent { value }); };
    page->add(std::make_unique<luil::slider_element>(luil::ui_element_id { kind_item, u8"volume" }, std::move(volume)));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const slider { root->make_element_provider({ kind_item, u8"volume" }) };

    // 조작할 수 있는 막대는 읽기 전용이 아니다.
    BOOL read_only { TRUE };
    REQUIRE(slider->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == FALSE);

    // 목표 값이 절대 메시지로 나간다.
    REQUIRE(slider->SetValue(7.5) == S_OK);
    REQUIRE(dispatched_value(host) == 7.5f);

    // 다음 frame 전에 같은 목표가 또 와도 같은 절대 값이다 — 오래된 발행본에서
    // 잰 델타가 겹쳐 두 배로 움직이는 자리가 없다.
    host.dispatched.clear();
    REQUIRE(slider->SetValue(7.5) == S_OK);
    REQUIRE(dispatched_value(host) == 7.5f);

    // 범위 밖은 자르지 않고 인자 오류다 — 무엇을 잘못 말했는지 알아야 한다.
    host.dispatched.clear();
    REQUIRE(slider->SetValue(11.0) == E_INVALIDARG);
    REQUIRE(slider->SetValue(-1.0) == E_INVALIDARG);
    REQUIRE(host.dispatched.empty());

    // 같은 값이면 할 일이 없다 (거절이 아니다).
    REQUIRE(slider->SetValue(3.0) == S_OK);
    REQUIRE(host.dispatched.empty());

    slider->Release();
    root->Release();
}

TEST_CASE("Zoom pane exposes RangeValue and carries absolute SetValue", "[win32][uia][zoom]")
{
    fake_uia_host host {};
    luil::zoom_view_config config {};
    config.owner = u8"canvas";
    config.zoom = 2.0f;
    config.zoom_to = [](const float value) { return luil::make_app_action(probe_value_intent { value }); };
    auto view { std::make_unique<luil::zoom_view_element>(config) };
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(view), { 0.0f, 0.0f, 400.0f, 300.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const pane { root->make_element_provider({ luil::ui_element_kind::zoom_view, u8"canvas" }) };
    VARIANT type {};
    REQUIRE(pane->GetPropertyValue(UIA_ControlTypePropertyId, &type) == S_OK);
    REQUIRE(type.lVal == UIA_PaneControlTypeId);
    VariantClear(&type);
    IUnknown* pattern { nullptr };
    REQUIRE(pane->GetPatternProvider(UIA_RangeValuePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    pattern->Release();
    double value { 0.0 };
    REQUIRE(pane->get_Value(&value) == S_OK);
    REQUIRE(value == 2.0);
    BOOL read_only { TRUE };
    REQUIRE(pane->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == FALSE);
    REQUIRE(pane->SetValue(3.0) == S_OK);
    REQUIRE(dispatched_value(host) == 3.0f);
    host.dispatched.clear();
    REQUIRE(pane->SetValue(3.0) == S_OK);
    REQUIRE(dispatched_value(host) == 3.0f);
    REQUIRE(pane->SetValue(100.0) == E_INVALIDARG);
    IUnknown* transform { nullptr };
    REQUIRE(pane->GetPatternProvider(UIA_TransformPatternId, &transform) == S_OK);
    REQUIRE(transform == nullptr);
    pane->Release();
    root->Release();
}

TEST_CASE("A slider without an absolute factory is read-only through UIA", "[win32][uia]")
{
    // 델타 factory만으로 절대 목표를 적용하면 중복 요청이 누적될 수 있다.
    // 절대값 액션이 없는 요소는 UIA에서 읽기 전용으로 제공한다.
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    luil::slider_config volume {};
    volume.maximum = 10.0f;
    volume.value = 3.0f;
    volume.change = [](const float delta) { return luil::make_app_action(probe_delta_intent { delta }); };
    page->add(std::make_unique<luil::slider_element>(luil::ui_element_id { kind_item, u8"volume" }, std::move(volume)));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const slider { root->make_element_provider({ kind_item, u8"volume" }) };

    BOOL read_only { FALSE };
    REQUIRE(slider->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == TRUE);
    REQUIRE(slider->SetValue(7.5) == E_ACCESSDENIED);
    REQUIRE(host.dispatched.empty());

    slider->Release();
    root->Release();
}

namespace {
    // 별점 하나를 담은 화면이다. 슬롯은 폭 200이라 별 다섯(28씩 140)이 왼쪽에 서고 칸이 다섯 선다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_rating_tree(
        const float value, const bool editable = true, const bool clearable = true, const luil::rating_precision precision = luil::rating_precision::whole)
    {
        auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        luil::rating_config config {};
        config.owner = u8"review";
        config.value = value;
        config.clearable = clearable;
        config.precision = precision;
        if (editable)
            config.change_to = [](const float target) { return luil::make_app_action(probe_value_intent { target }); };
        page->add(std::make_unique<luil::rating_element>(std::move(config)));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    }

    const luil::ui_element_id rating_id { luil::ui_element_kind::rating, u8"review" };
}

TEST_CASE("A rating serves range value and value patterns with the step of a star", "[win32][uia][rating]")
{
    fake_uia_host host {};
    host.tree = make_rating_tree(3.0f);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const rating { root->make_element_provider(rating_id) };

    // 범위 값이다. 값과 경계와 읽기 전용 여부를 낸다.
    double number { -1.0 };
    REQUIRE(rating->get_Value(&number) == S_OK);
    REQUIRE(number == 3.0);
    REQUIRE(rating->get_Minimum(&number) == S_OK);
    REQUIRE(number == 0.0);
    REQUIRE(rating->get_Maximum(&number) == S_OK);
    REQUIRE(number == 5.0);
    BOOL read_only { TRUE };
    REQUIRE(rating->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == FALSE);
    // 걸음과 한 별이 SmallChange·LargeChange로 나온다.
    REQUIRE(rating->get_SmallChange(&number) == S_OK);
    REQUIRE(number == 1.0);
    REQUIRE(rating->get_LargeChange(&number) == S_OK);
    REQUIRE(number == 1.0);

    // 값 글이 비지 않아 Value 패턴도 함께 선다.
    IUnknown* pattern { nullptr };
    REQUIRE(rating->GetPatternProvider(UIA_ValuePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    IValueProvider* text { nullptr };
    REQUIRE(pattern->QueryInterface(__uuidof(IValueProvider), reinterpret_cast<void**>(&text)) == S_OK);
    BSTR spoken { nullptr };
    REQUIRE(text->get_Value(&spoken) == S_OK);
    REQUIRE(std::wstring { spoken, SysStringLen(spoken) } == L"3 / 5");
    SysFreeString(spoken);
    // 글로 값을 정할 수는 없다. 텍스트 칸이 아니다.
    REQUIRE(text->SetValue(L"4") == E_ACCESSDENIED);
    text->Release();
    pattern->Release();

    // 이름은 기본 문구다.
    REQUIRE(read_text_property(*rating, UIA_NamePropertyId) == L"별점");

    rating->Release();
    root->Release();
}

TEST_CASE("A half star rating announces half a star as its small change", "[win32][uia][rating]")
{
    fake_uia_host host {};
    host.tree = make_rating_tree(3.5f, true, true, luil::rating_precision::half);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const rating { root->make_element_provider(rating_id) };

    double number { -1.0 };
    REQUIRE(rating->get_SmallChange(&number) == S_OK);
    REQUIRE(number == 0.5);
    REQUIRE(rating->get_LargeChange(&number) == S_OK);
    REQUIRE(number == 1.0);

    rating->Release();
    root->Release();
}

TEST_CASE("A slider still announces no step and the change getters need a live element", "[win32][uia][rating]")
{
    fake_uia_host host {};
    host.tree = make_page_tree(3.0f);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const slider { root->make_element_provider({ kind_item, u8"volume" }) };

    // 델타로 움직이는 막대는 걸음을 채우지 않아 지금처럼 0이다.
    double number { -1.0 };
    REQUIRE(slider->get_SmallChange(&number) == S_OK);
    REQUIRE(number == 0.0);
    REQUIRE(slider->get_LargeChange(&number) == S_OK);
    REQUIRE(number == 0.0);
    // 범위가 없는 요소도 0이다.
    luil::win32::uia_element_provider* const label { root->make_element_provider({ kind_item, u8"hint" }) };
    number = -1.0;
    REQUIRE(label->get_SmallChange(&number) == S_OK);
    REQUIRE(number == 0.0);
    label->Release();

    // 요소가 tree에서 사라지면 알린다.
    host.tree = make_rating_tree(3.0f);
    REQUIRE(slider->get_SmallChange(&number) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    REQUIRE(slider->get_LargeChange(&number) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));

    slider->Release();
    root->Release();
}

namespace {
    struct probe_color_intent
    {
        luil::hsv_color value {};
    };

    // 알파를 켠 색 고르기와 닫힌 색 칸을 담은 화면이다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_color_tree(const bool open = false)
    {
        auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        luil::color_picker_config picker {};
        picker.owner = u8"paint";
        picker.value = { 225.0f, 0.8f, 1.0f, 0.5f };
        picker.alpha = true;
        picker.change_to = [](const luil::hsv_color value) { return luil::make_app_action(probe_color_intent { value }); };
        page->add(std::make_unique<luil::color_picker_element>(std::move(picker)));
        luil::color_field_config field {};
        field.owner = u8"swatch";
        field.value = { 225.0f, 0.8f, 1.0f, 0.5f };
        field.open = open;
        field.set_open = [](const bool state) { return luil::make_app_action(probe_state_intent { state }); };
        page->add(std::make_unique<luil::color_field_element>(std::move(field)));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 300.0f, 400.0f }, 1.0f));
    }

    [[nodiscard]] std::u8string paint_part(const std::u8string_view name)
    {
        std::u8string owner { u8"paint" };
        owner += u8'\u001f';
        owner += name;
        return owner;
    }
}

TEST_CASE("The color plane serves only a value and the bars serve a range with their steps", "[win32][uia][color-picker]")
{
    fake_uia_host host {};
    host.tree = make_color_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const plane { root->make_element_provider(luil::color_picker_element::plane_id(u8"paint")) };
    luil::win32::uia_element_provider* const hue { root->make_element_provider({ luil::ui_element_kind::color_picker_bar, paint_part(u8"hue") }) };
    luil::win32::uia_element_provider* const alpha { root->make_element_provider({ luil::ui_element_kind::color_picker_bar, paint_part(u8"alpha") }) };

    // 판은 두 값을 글로만 알린다. RangeValue가 서지 않는다.
    IUnknown* pattern { nullptr };
    REQUIRE(plane->GetPatternProvider(UIA_RangeValuePatternId, &pattern) == S_OK);
    REQUIRE(pattern == nullptr);
    REQUIRE(plane->GetPatternProvider(UIA_ValuePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    pattern->Release();
    pattern = nullptr;
    REQUIRE(read_text_property(*plane, UIA_NamePropertyId) == L"채도와 명도");

    // 막대의 걸음은 1과 10이다. 값은 색상의 도와 알파의 백분율이다.
    double number { -1.0 };
    REQUIRE(hue->get_SmallChange(&number) == S_OK);
    REQUIRE(number == 1.0);
    REQUIRE(hue->get_LargeChange(&number) == S_OK);
    REQUIRE(number == 10.0);
    REQUIRE(hue->get_Value(&number) == S_OK);
    REQUIRE(number == 225.0);
    REQUIRE(hue->get_Maximum(&number) == S_OK);
    REQUIRE(number == 360.0);
    REQUIRE(alpha->get_Value(&number) == S_OK);
    REQUIRE(number == 50.0);
    REQUIRE(alpha->get_LargeChange(&number) == S_OK);
    REQUIRE(number == 10.0);
    BOOL read_only { TRUE };
    REQUIRE(hue->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == FALSE);

    // 값 정하기는 그 채널만 바꾼 절대 메시지다.
    REQUIRE(hue->SetValue(90.0) == S_OK);
    REQUIRE(host.dispatched.size() == 1u);
    const auto* const message { std::get_if<luil::app_message>(&host.dispatched.front()) };
    REQUIRE(message != nullptr);
    REQUIRE(message->get<probe_color_intent>() != nullptr);
    REQUIRE(message->get<probe_color_intent>()->value == luil::hsv_color { 90.0f, 0.8f, 1.0f, 0.5f });

    alpha->Release();
    hue->Release();
    plane->Release();
    root->Release();
}

TEST_CASE("The color picker root reads its hex value and refuses to take one as text", "[win32][uia][color-picker]")
{
    fake_uia_host host {};
    host.tree = make_color_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const picker { root->make_element_provider({ luil::ui_element_kind::color_picker, u8"paint" }) };

    IUnknown* pattern { nullptr };
    REQUIRE(picker->GetPatternProvider(UIA_ValuePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    IValueProvider* text { nullptr };
    REQUIRE(pattern->QueryInterface(__uuidof(IValueProvider), reinterpret_cast<void**>(&text)) == S_OK);
    BSTR spoken { nullptr };
    REQUIRE(text->get_Value(&spoken) == S_OK);
    REQUIRE(std::wstring { spoken, SysStringLen(spoken) } == L"#3366FF80");
    SysFreeString(spoken);
    // 글로 색을 정하는 길은 16진 칸이다. root는 읽기 전용이다.
    REQUIRE(text->SetValue(L"#000000") == E_ACCESSDENIED);
    REQUIRE(host.dispatched.empty());
    text->Release();
    pattern->Release();
    REQUIRE(read_text_property(*picker, UIA_NamePropertyId) == L"색");

    picker->Release();
    root->Release();
}

TEST_CASE("The color field expands by a target state message", "[win32][uia][color-picker]")
{
    fake_uia_host host {};
    host.tree = make_color_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const field { root->make_element_provider({ luil::ui_element_kind::color_field, u8"swatch" }) };

    ExpandCollapseState state { ExpandCollapseState_Expanded };
    REQUIRE(field->get_ExpandCollapseState(&state) == S_OK);
    REQUIRE(state == ExpandCollapseState_Collapsed);
    REQUIRE(field->Expand() == S_OK);
    REQUIRE(host.dispatched.size() == 1u);
    const auto* const message { std::get_if<luil::app_message>(&host.dispatched.front()) };
    REQUIRE(message != nullptr);
    REQUIRE(message->get<probe_state_intent>() != nullptr);
    REQUIRE(message->get<probe_state_intent>()->state == true);
    // 값은 16진 글이다 (알파를 끈 칸이라 여섯 자리다).
    IUnknown* pattern { nullptr };
    REQUIRE(field->GetPatternProvider(UIA_ValuePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    IValueProvider* text { nullptr };
    REQUIRE(pattern->QueryInterface(__uuidof(IValueProvider), reinterpret_cast<void**>(&text)) == S_OK);
    BSTR spoken { nullptr };
    REQUIRE(text->get_Value(&spoken) == S_OK);
    REQUIRE(std::wstring { spoken, SysStringLen(spoken) } == L"#3366FF");
    SysFreeString(spoken);
    text->Release();
    pattern->Release();

    field->Release();
    root->Release();
}

namespace {
    // 범위만 내주는 element다. 경계·값·걸음을 정한 그대로 알린다.
    class range_probe final : public luil::ui_element
    {
    public:
        range_probe(luil::ui_element_id id, const luil::access_range range)
            : ui_element { std::move(id) }
            , range_ { range }
        {
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] luil::access_info accessibility() const override
        {
            luil::access_info info { .role = luil::access_role::slider, .name = u8"probe" };
            info.range = range_;
            return info;
        }

    private:
        luil::access_range range_ {};
    };
}

TEST_CASE("A display only rating hands its fractional average to UIA as the decimal the app wrote", "[win32][uia][rating]")
{
    // 평균 별점은 float 4.3이다. 이진 오차를 그대로 double로 옮기면 4.30000019로 읽힌다.
    fake_uia_host host {};
    host.tree = make_rating_tree(4.3f, false);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const rating { root->make_element_provider(rating_id) };

    double number { -1.0 };
    REQUIRE(rating->get_Value(&number) == S_OK);
    REQUIRE(number == 4.3);
    REQUIRE(rating->get_Minimum(&number) == S_OK);
    REQUIRE(number == 0.0);
    REQUIRE(rating->get_Maximum(&number) == S_OK);
    REQUIRE(number == 5.0);
    BOOL read_only { FALSE };
    REQUIRE(rating->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == TRUE);

    rating->Release();
    root->Release();
}

TEST_CASE("Every range value getter hands a float to UIA as its shortest decimal", "[win32][uia]")
{
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    page->add(std::make_unique<range_probe>(luil::ui_element_id { kind_item, u8"level" }, luil::access_range { .minimum = 0.1f, .maximum = 4.3f, .value = 2.7f, .step = 0.1f, .page = 0.3f }));
    fake_uia_host host {};
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const level { root->make_element_provider({ kind_item, u8"level" }) };

    double number { -1.0 };
    REQUIRE(level->get_Value(&number) == S_OK);
    REQUIRE(number == 2.7);
    REQUIRE(level->get_Minimum(&number) == S_OK);
    REQUIRE(number == 0.1);
    REQUIRE(level->get_Maximum(&number) == S_OK);
    REQUIRE(number == 4.3);
    REQUIRE(level->get_SmallChange(&number) == S_OK);
    REQUIRE(number == 0.1);
    REQUIRE(level->get_LargeChange(&number) == S_OK);
    REQUIRE(number == 0.3);

    // 읽은 경계를 그대로 되돌려 정하는 값은 범위 안이다. 밖은 여전히 인자 오류다.
    // 이 요소는 값을 받을 액션이 없어 범위 안의 값이 접근 거부로 끝난다.
    REQUIRE(level->SetValue(0.1) == E_ACCESSDENIED);
    REQUIRE(level->SetValue(4.3) == E_ACCESSDENIED);
    REQUIRE(level->SetValue(0.09) == E_INVALIDARG);
    REQUIRE(level->SetValue(4.31) == E_INVALIDARG);

    level->Release();
    root->Release();
}

TEST_CASE("A range value change event carries the decimal the app wrote", "[win32][uia]")
{
    const auto make_level_tree = [](const float level) {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add(std::make_unique<luil::slider_element>(luil::ui_element_id { kind_item, u8"level" }, luil::slider_config { .minimum = 0.0f, .maximum = 10.0f, .value = level }));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    };

    fake_uia_host host {};
    host.tree = make_level_tree(4.3f);
    const luil::access_snapshot before { luil::make_access_snapshot(*host.tree) };
    auto* const root { new luil::win32::uia_root_provider { host } };
    recording_event_sink sink {};
    sink.root = static_cast<IRawElementProviderSimple*>(root);
    root->set_event_sink_for_test(sink);

    host.tree = make_level_tree(4.4f);
    root->announce_changes(luil::diff_access_snapshots(before, luil::make_access_snapshot(*host.tree)));
    REQUIRE(sink.records.size() == 1u);
    REQUIRE(sink.records[0].property == UIA_RangeValueValuePropertyId);
    REQUIRE(sink.records[0].old_number == 4.3);
    REQUIRE(sink.records[0].new_number == 4.4);

    root->Release();
}

TEST_CASE("Setting a rating value through UIA rounds to a star and refuses the out of range", "[win32][uia][rating]")
{
    fake_uia_host host {};
    host.tree = make_rating_tree(3.0f);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const rating { root->make_element_provider(rating_id) };

    // 격자 값은 그대로, 사이 값은 가장 가까운 별로 간다. 같은 거리면 큰 쪽이다.
    REQUIRE(rating->SetValue(5.0) == S_OK);
    REQUIRE(dispatched_value(host) == 5.0f);
    host.dispatched.clear();
    REQUIRE(rating->SetValue(4.2) == S_OK);
    REQUIRE(dispatched_value(host) == 4.0f);
    host.dispatched.clear();
    REQUIRE(rating->SetValue(1.5) == S_OK);
    REQUIRE(dispatched_value(host) == 2.0f);
    host.dispatched.clear();
    // 지울 수 있으면 0도 값이다.
    REQUIRE(rating->SetValue(0.0) == S_OK);
    REQUIRE(dispatched_value(host) == 0.0f);

    // 범위 밖은 자르지 않고 인자 오류다.
    host.dispatched.clear();
    REQUIRE(rating->SetValue(6.0) == E_INVALIDARG);
    REQUIRE(rating->SetValue(-1.0) == E_INVALIDARG);
    REQUIRE(host.dispatched.empty());
    // 반올림한 값이 현재 값이면 할 일이 없다 (거절이 아니다).
    REQUIRE(rating->SetValue(3.0) == S_OK);
    REQUIRE(rating->SetValue(3.3) == S_OK);
    REQUIRE(host.dispatched.empty());

    rating->Release();
    root->Release();
}

TEST_CASE("A rating that cannot be cleared refuses zero once it has a value", "[win32][uia][rating]")
{
    fake_uia_host host {};
    host.tree = make_rating_tree(3.0f, true, false);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const rating { root->make_element_provider(rating_id) };

    // 최소가 한 걸음이라 provider가 범위 밖으로 거절한다.
    double number { -1.0 };
    REQUIRE(rating->get_Minimum(&number) == S_OK);
    REQUIRE(number == 1.0);
    REQUIRE(rating->SetValue(0.0) == E_INVALIDARG);
    REQUIRE(host.dispatched.empty());
    REQUIRE(rating->SetValue(1.0) == S_OK);
    REQUIRE(dispatched_value(host) == 1.0f);

    // 아직 매기지 않았으면 최소가 0이다.
    host.tree = make_rating_tree(0.0f, true, false);
    REQUIRE(rating->get_Minimum(&number) == S_OK);
    REQUIRE(number == 0.0);

    rating->Release();
    root->Release();
}

TEST_CASE("A display only rating is read only through UIA", "[win32][uia][rating]")
{
    fake_uia_host host {};
    host.tree = make_rating_tree(4.3f, false);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const rating { root->make_element_provider(rating_id) };

    double number { -1.0 };
    REQUIRE(rating->get_Value(&number) == S_OK);
    REQUIRE(static_cast<float>(number) == 4.3f);
    BOOL read_only { FALSE };
    REQUIRE(rating->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == TRUE);
    REQUIRE(rating->SetValue(4.0) == E_ACCESSDENIED);
    REQUIRE(host.dispatched.empty());
    // 평균 값 글도 읽힌다.
    IUnknown* pattern { nullptr };
    REQUIRE(rating->GetPatternProvider(UIA_ValuePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    IValueProvider* text { nullptr };
    REQUIRE(pattern->QueryInterface(__uuidof(IValueProvider), reinterpret_cast<void**>(&text)) == S_OK);
    BSTR spoken { nullptr };
    REQUIRE(text->get_Value(&spoken) == S_OK);
    REQUIRE(std::wstring { spoken, SysStringLen(spoken) } == L"4.3 / 5");
    SysFreeString(spoken);
    text->Release();
    pattern->Release();

    rating->Release();
    root->Release();
}

TEST_CASE("The cells of a rating are not children in the UIA tree", "[win32][uia][rating]")
{
    fake_uia_host host {};
    host.tree = make_rating_tree(3.0f);
    auto* const root { new luil::win32::uia_root_provider { host } };

    // 구조인 root panel이 접혀 별점이 표면 root의 유일한 자식이다. 칸은 역할이 없어 접힌다.
    IRawElementProviderFragment* first { nullptr };
    REQUIRE(root->Navigate(NavigateDirection_FirstChild, &first) == S_OK);
    REQUIRE(first != nullptr);
    auto* const rating { static_cast<luil::win32::uia_element_provider*>(first) };
    REQUIRE(rating->element_id() == rating_id);
    IRawElementProviderFragment* child { nullptr };
    REQUIRE(rating->Navigate(NavigateDirection_FirstChild, &child) == S_OK);
    REQUIRE(child == nullptr);
    IRawElementProviderFragment* sibling { nullptr };
    REQUIRE(rating->Navigate(NavigateDirection_NextSibling, &sibling) == S_OK);
    REQUIRE(sibling == nullptr);

    rating->Release();
    root->Release();
}

TEST_CASE("A UIA write cannot reach behind a modal", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto behind { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"behind" }, luil::text_button_config { .text = u8"뒤" }) };
    behind->set_action(luil::ui_trigger::left_click, tagged_action(u8"behind"));
    page->add(std::move(behind));
    auto dialog { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"dialog" }) };
    dialog->set_focus_trap(true);
    auto inside { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"inside" }, luil::text_button_config { .text = u8"안" }) };
    inside->set_action(luil::ui_trigger::left_click, tagged_action(u8"inside"));
    dialog->add(std::move(inside));
    page->add(std::move(dialog));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    // scrim이 포인터를 막고 가둠이 키보드를 막는 그 자리를 보조 기술도 지난다.
    luil::win32::uia_element_provider* const behind_provider { root->make_element_provider({ kind_item, u8"behind" }) };
    REQUIRE(behind_provider->Invoke() == static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED));
    REQUIRE(behind_provider->SetFocus() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION));
    REQUIRE(host.dispatched.empty());
    REQUIRE(host.focus_requested == luil::ui_element_id {});

    luil::win32::uia_element_provider* const inside_provider { root->make_element_provider({ kind_item, u8"inside" }) };
    REQUIRE(inside_provider->Invoke() == S_OK);
    REQUIRE(dispatched_tag(host) == u8"inside");

    inside_provider->Release();
    behind_provider->Release();
    root->Release();
}

TEST_CASE("What a modal scrim covers is not in the UIA tree", "[win32][uia][modal]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto behind { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"behind" }, luil::text_button_config { .text = u8"뒤" }) };
    behind->set_action(luil::ui_trigger::left_click, tagged_action(u8"behind"));
    page->add(std::move(behind));
    auto dialog { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"dialog" }) };
    dialog->set_focus_trap(true);
    auto scrim { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"scrim" }) };
    scrim->set_hit_opaque(true);
    dialog->add(std::move(scrim));
    auto inside { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"inside" }, luil::text_button_config { .text = u8"안" }) };
    inside->set_action(luil::ui_trigger::left_click, tagged_action(u8"inside"));
    dialog->add(std::move(inside));
    page->add(std::move(dialog));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    // 첫 자식부터가 dialog 안이다 — 화면 읽기가 뒤로 걸어 나갈 자리가 없다.
    IRawElementProviderFragment* first { nullptr };
    REQUIRE(root->Navigate(NavigateDirection_FirstChild, &first) == S_OK);
    REQUIRE(first != nullptr);
    auto* const first_provider { static_cast<luil::win32::uia_element_provider*>(first) };
    REQUIRE(first_provider->element_id() == luil::ui_element_id { kind_item, u8"inside" });

    // 뜨기 전에 쥔 참조는 없어진 요소의 답을 받는다.
    luil::win32::uia_element_provider* const behind_provider { root->make_element_provider({ kind_item, u8"behind" }) };
    REQUIRE(behind_provider->Invoke() == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    REQUIRE(host.dispatched.empty());

    behind_provider->Release();
    first_provider->Release();
    root->Release();
}

TEST_CASE("UIA SetFocus asks the input thread for the logical focus", "[win32][uia]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto stop { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"confirm" }, luil::text_button_config { .text = u8"확인" }) };
    stop->set_action(luil::ui_trigger::left_click, tagged_action(u8"confirm"));
    page->add(std::move(stop));
    page->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"hint" }, luil::label_config { .text = u8"안내" }));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    // 초점은 tree가 아니라 입력 상태라 여기서 세우지 않고 청한다.
    luil::win32::uia_element_provider* const button { root->make_element_provider({ kind_item, u8"confirm" }) };
    REQUIRE(button->SetFocus() == S_OK);
    REQUIRE(host.focus_requested == luil::ui_element_id { kind_item, u8"confirm" });

    // 자리가 아닌 것은 청하지 않는다 — 청해도 서지 않을 것을 S_OK로 답하면 거짓말이다.
    host.focus_requested = {};
    luil::win32::uia_element_provider* const label { root->make_element_provider({ kind_item, u8"hint" }) };
    REQUIRE(label->SetFocus() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION));
    REQUIRE(host.focus_requested == luil::ui_element_id {});

    label->Release();
    button->Release();
    root->Release();
}

TEST_CASE("UIA focus follows the logical focus, not the OS focus", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_page_tree();
    host.focus = { kind_item, u8"confirm" };
    auto* const root { new luil::win32::uia_root_provider { host } };

    IRawElementProviderFragment* focused { nullptr };
    REQUIRE(root->GetFocus(&focused) == S_OK);
    REQUIRE(focused != nullptr);
    auto* const button { static_cast<luil::win32::uia_element_provider*>(focused) };
    REQUIRE(button->element_id().owner == u8"confirm");
    VARIANT has_focus {};
    REQUIRE(button->GetPropertyValue(UIA_HasKeyboardFocusPropertyId, &has_focus) == S_OK);
    REQUIRE(has_focus.vt == VT_BOOL);
    REQUIRE(has_focus.boolVal == VARIANT_TRUE);
    button->Release();

    // 초점이 없으면 답도 없다.
    host.focus = {};
    IRawElementProviderFragment* none { nullptr };
    REQUIRE(root->GetFocus(&none) == S_OK);
    REQUIRE(none == nullptr);

    root->Release();
}

TEST_CASE("A UIA provider re-resolves its element from the newest tree", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_page_tree(3.0f);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const slider { root->make_element_provider({ kind_item, u8"volume" }) };

    double value { 0.0 };
    REQUIRE(slider->get_Value(&value) == S_OK);
    REQUIRE(value == 3.0);

    // frame이 tree를 통째로 갈아끼워도 provider는 id로 지금 tree에 다시 묻는다.
    host.tree = make_page_tree(7.0f);
    REQUIRE(slider->get_Value(&value) == S_OK);
    REQUIRE(value == 7.0);

    slider->Release();
    root->Release();
}

TEST_CASE("UIA runtime ids stay stable per element and differ between elements", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_page_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const slider { root->make_element_provider({ kind_item, u8"volume" }) };
    luil::win32::uia_element_provider* const button { root->make_element_provider({ kind_item, u8"confirm" }) };

    const std::vector<int> first { runtime_id_of(*slider) };
    REQUIRE(runtime_id_of(*slider) == first);
    REQUIRE(runtime_id_of(*button) != first);

    button->Release();
    slider->Release();
    root->Release();
}

TEST_CASE("UIA queries use the scrolled popup viewport and exclude its arrow strips", "[win32][uia][popup]")
{
    fake_uia_host host {};
    host.content_offset_y = 100;
    host.viewport = luil::rect_f { 0.0f, 16.0f, 200.0f, 68.0f };
    auto panel { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    panel->arrange({ { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f });
    auto shown { std::make_unique<role_probe>(luil::ui_element_id { kind_item, u8"shown" }, luil::access_role::button) };
    shown->arrange({ { 0.0f, 100.0f, 200.0f, 40.0f }, 1.0f });
    panel->add(std::move(shown));
    auto hidden { std::make_unique<role_probe>(luil::ui_element_id { kind_item, u8"hidden" }, luil::access_role::button) };
    hidden->arrange({ { 0.0f, 0.0f, 200.0f, 40.0f }, 1.0f });
    panel->add(std::move(hidden));
    host.tree = std::make_shared<const luil::ui_tree>(std::move(panel));
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const visible { root->make_element_provider({ kind_item, u8"shown" }) };
    auto* const offscreen { root->make_element_provider({ kind_item, u8"hidden" }) };

    UiaRect bounds {};
    REQUIRE(visible->get_BoundingRectangle(&bounds) == S_OK);
    REQUIRE(bounds.top == 16.0);
    REQUIRE(bounds.height == 24.0);
    REQUIRE(offscreen->get_BoundingRectangle(&bounds) == S_OK);
    REQUIRE(bounds.height == 0.0);
    VARIANT property {};
    REQUIRE(offscreen->GetPropertyValue(UIA_IsOffscreenPropertyId, &property) == S_OK);
    REQUIRE(property.vt == VT_BOOL);
    REQUIRE(property.boolVal == VARIANT_TRUE);

    IRawElementProviderFragment* hit { nullptr };
    REQUIRE(root->ElementProviderFromPoint(10.0, 20.0, &hit) == S_OK);
    REQUIRE(hit != nullptr);
    REQUIRE(hit->get_BoundingRectangle(&bounds) == S_OK);
    REQUIRE(bounds.top == 16.0);
    REQUIRE(bounds.height == 24.0);
    hit->Release();
    hit = nullptr;
    REQUIRE(root->ElementProviderFromPoint(10.0, 8.0, &hit) == S_OK);
    REQUIRE(hit == nullptr);

    host.content_offset_y = 200;
    REQUIRE(visible->get_BoundingRectangle(&bounds) == S_OK);
    REQUIRE(bounds.height == 0.0);
    offscreen->Release();
    visible->Release();
    root->Release();
}

TEST_CASE("A UIA bounding rectangle is the clipped client rectangle", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_page_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const label { root->make_element_provider({ kind_item, u8"hint" }) };

    // 창이 없어 화면 원점만 빠진다 — client 물리 픽셀 그대로다 (배율을 곱하지 않는다).
    UiaRect rect {};
    REQUIRE(label->get_BoundingRectangle(&rect) == S_OK);
    REQUIRE(rect.left == 0.0);
    REQUIRE(rect.top == 0.0);
    REQUIRE(rect.width == 200.0);
    REQUIRE(rect.height == 100.0);

    label->Release();
    root->Release();
}

namespace {
    // 자식을 자기 아래(y 60)에 두고 자기 높이(40)로 자르는 컨테이너다. 자식은 통째로 잘려 보이지 않는다.
    class clipping_strip final : public luil::ui_element
    {
    public:
        explicit clipping_strip(luil::ui_element_id id)
            : ui_element { std::move(id) }
        {
            set_clip_children(true);
        }

        void add(std::unique_ptr<ui_element> child)
        {
            add_child(std::move(child));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds({ context.slot.x, context.slot.y, context.slot.width, 40.0f });
            luil::arrange_context below { context };
            below.slot = { context.slot.x, context.slot.y + 60.0f, context.slot.width, 30.0f };
            for (const std::unique_ptr<ui_element>& child : children())
                child->arrange(below);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };
}

TEST_CASE("A built element clipped out of view reads as offscreen", "[win32][uia]")
{
    // 흘러 통째로 가려진 칸(고정 열 아래의 칸, 왼쪽 밖으로 흘린 머리글)은 사각형이 비어 있다. UIA는 빈 사각형에서
    // IsOffscreen을 정하지 않고 기본값(거짓)을 내므로 provider가 답한다. 보이는 칸은 지금처럼 UIA 기본값에 맡긴다.
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto strip { std::make_unique<clipping_strip>(luil::ui_element_id { kind_panel, u8"strip" }) };
    luil::label_config hidden {};
    hidden.text = u8"가려짐";
    strip->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"hidden" }, std::move(hidden)));
    page->add(std::move(strip));
    luil::label_config visible {};
    visible.text = u8"보임";
    page->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"visible" }, std::move(visible)));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const label { root->make_element_provider({ kind_item, u8"hidden" }) };
    luil::win32::uia_element_provider* const shown_label { root->make_element_provider({ kind_item, u8"visible" }) };

    UiaRect rect { 1.0, 1.0, 1.0, 1.0 };
    REQUIRE(label->get_BoundingRectangle(&rect) == S_OK);
    REQUIRE(rect.width == 0.0);
    REQUIRE(rect.height == 0.0);
    VARIANT offscreen {};
    REQUIRE(label->GetPropertyValue(UIA_IsOffscreenPropertyId, &offscreen) == S_OK);
    REQUIRE(offscreen.vt == VT_BOOL);
    REQUIRE(offscreen.boolVal == VARIANT_TRUE);

    VARIANT shown {};
    REQUIRE(shown_label->GetPropertyValue(UIA_IsOffscreenPropertyId, &shown) == S_OK);
    REQUIRE(shown.vt == VT_EMPTY);

    shown_label->Release();
    label->Release();
    root->Release();
}

TEST_CASE("A cached provider cannot execute under a parent hidden in the new frame", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_section_tree(false);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const child { root->make_element_provider({ kind_item, u8"child" }) };
    REQUIRE(child->Invoke() == S_OK);
    REQUIRE(dispatched_tag(host) == u8"child");
    host.dispatched.clear();

    // 다음 frame이 부모만 숨겼다. 자식의 플래그는 참으로 남지만 사람의 손이
    // 닿지 않는 자리다 — 쥐고 있던 provider로도 실행과 초점이 서지 않는다.
    host.tree = make_section_tree(true);
    REQUIRE(child->Invoke() == static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED));
    REQUIRE(child->SetFocus() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION));
    REQUIRE(host.dispatched.empty());
    REQUIRE(host.focus_requested == luil::ui_element_id {});

    child->Release();
    root->Release();
}

TEST_CASE("UIA navigation stays calm on a tree without a root", "[win32][uia]")
{
    fake_uia_host host {};
    // 공개 API가 허용하는 입력이다 — 앱이 빈 tree를 게시해도 탐색은 충돌 없이
    // 빈 답을 낸다.
    host.tree = std::make_shared<const luil::ui_tree>(nullptr);
    host.focus = { kind_item, u8"gone" };
    auto* const root { new luil::win32::uia_root_provider { host } };

    IRawElementProviderFragment* fragment { nullptr };
    REQUIRE(root->Navigate(NavigateDirection_FirstChild, &fragment) == S_OK);
    REQUIRE(fragment == nullptr);
    REQUIRE(root->Navigate(NavigateDirection_LastChild, &fragment) == S_OK);
    REQUIRE(fragment == nullptr);
    // 초점 id가 남아 있어도 빈 tree에는 없는 것이다.
    REQUIRE(root->GetFocus(&fragment) == S_OK);
    REQUIRE(fragment == nullptr);

    // 쥐고 있던 요소 provider도 같은 답이다 — 사라진 것으로 낡는다.
    luil::win32::uia_element_provider* const stale { root->make_element_provider({ kind_item, u8"gone" }) };
    REQUIRE(stale->Navigate(NavigateDirection_Parent, &fragment) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));

    stale->Release();
    root->Release();
}

TEST_CASE("A full UIA sibling traversal of thousands of items stays flat", "[win32][uia]")
{
    // 형제 이동마다 root에서 부모를 재귀 탐색하면 긴 평면 목록의 순회가 항목
    // 수의 제곱이 된다 — 색인 답은 목록 길이와 무관하다. 시간 상한은 색인
    // 걸음에는 헐겁고 제곱 걸음에는 한참 모자라는 값이다.
    constexpr std::size_t item_count { 4000 };
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    for (std::size_t index = 0; index < item_count; ++index)
        page->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, numbered_owner(u8"item", index) }, luil::label_config { .text = u8"항목" }));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100000.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    const std::chrono::steady_clock::time_point started { std::chrono::steady_clock::now() };

    // 앞으로 완주 — 순서와 개수가 정확해야 한다.
    IRawElementProviderFragment* fragment { nullptr };
    REQUIRE(root->Navigate(NavigateDirection_FirstChild, &fragment) == S_OK);
    std::size_t visited { 0 };
    while (fragment != nullptr)
    {
        auto* const provider { static_cast<luil::win32::uia_element_provider*>(fragment) };
        if (provider->element_id().owner != numbered_owner(u8"item", visited))
            break;
        ++visited;
        IRawElementProviderFragment* next { nullptr };
        REQUIRE(provider->Navigate(NavigateDirection_NextSibling, &next) == S_OK);
        fragment->Release();
        fragment = next;
    }
    REQUIRE(visited == item_count);

    // 뒤로도 완주한다.
    REQUIRE(root->Navigate(NavigateDirection_LastChild, &fragment) == S_OK);
    visited = 0;
    while (fragment != nullptr)
    {
        auto* const provider { static_cast<luil::win32::uia_element_provider*>(fragment) };
        if (provider->element_id().owner != numbered_owner(u8"item", item_count - 1 - visited))
            break;
        ++visited;
        IRawElementProviderFragment* previous { nullptr };
        REQUIRE(provider->Navigate(NavigateDirection_PreviousSibling, &previous) == S_OK);
        fragment->Release();
        fragment = previous;
    }
    REQUIRE(visited == item_count);

    const std::chrono::milliseconds elapsed { std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started) };
    REQUIRE(elapsed < std::chrono::milliseconds { 2000 });

    root->Release();
}

namespace {
    // 디버그 출력에 그 글이 몇 번 나갔는지 센다.
    class debug_output_counter final
    {
    public:
        explicit debug_output_counter(std::wstring text)
        {
            text_ = std::move(text);
            count_ = 0;
            handler_ = AddVectoredExceptionHandler(1, &observe);
        }
        debug_output_counter(const debug_output_counter&) = delete;
        debug_output_counter& operator=(const debug_output_counter&) = delete;
        ~debug_output_counter()
        {
            RemoveVectoredExceptionHandler(handler_);
        }

        [[nodiscard]] int count() const noexcept
        {
            return count_;
        }

    private:
        static LONG CALLBACK observe(EXCEPTION_POINTERS* const pointers)
        {
            const EXCEPTION_RECORD& record { *pointers->ExceptionRecord };
            if (record.ExceptionCode == DBG_PRINTEXCEPTION_WIDE_C && record.NumberParameters >= 2 && text_ == reinterpret_cast<const wchar_t*>(record.ExceptionInformation[1]))
                ++count_;
            return EXCEPTION_CONTINUE_SEARCH;
        }

        static inline std::wstring text_ {};
        static inline int count_ { 0 };
        void* handler_ { nullptr };
    };

    // 항목을 찾다 던지는 모델 container다.
    class throwing_item_panel final : public luil::ui_element, public luil::access_item_model
    {
    public:
        bool out_of_memory { true };

        using ui_element::ui_element;

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] luil::access_info accessibility() const override
        {
            return { .role = luil::access_role::list, .name = u8"items" };
        }

        [[nodiscard]] const luil::access_item_model* access_items() const noexcept override
        {
            return this;
        }

        [[nodiscard]] std::size_t access_item_count() const noexcept override
        {
            return 1;
        }

        [[nodiscard]] luil::ui_element_id access_item_id(std::size_t) const override
        {
            return { kind_item, u8"far" };
        }

        [[nodiscard]] std::optional<std::size_t> access_item_index(const luil::ui_element_id&) const override
        {
            if (out_of_memory)
                throw std::bad_alloc {};
            throw std::runtime_error { "item" };
        }

        [[nodiscard]] std::u8string_view access_item_name(std::size_t) const override
        {
            return u8"far";
        }

        [[nodiscard]] std::vector<std::size_t> access_selected_indices() const override
        {
            return {};
        }

        [[nodiscard]] luil::access_item_position access_item_position_of(std::size_t) const override
        {
            return {};
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> access_item_probe(std::size_t) const override
        {
            return nullptr;
        }

        [[nodiscard]] std::optional<std::vector<luil::input_action>> access_realize(std::size_t) const override
        {
            return std::nullopt;
        }
    };
}

TEST_CASE("Asking where an unbuilt item stands turns exceptions into HRESULTs too", "[win32][uia][exception-barrier]")
{
    fake_uia_host host {};
    auto list { std::make_unique<throwing_item_panel>(luil::ui_element_id { kind_panel, u8"items" }) };
    throwing_item_panel& model { *list };
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(list), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const far_item { root->make_element_provider({ kind_item, u8"far" }, { kind_panel, u8"items" }) };

    const debug_output_counter diagnostics { L"The accessibility query threw an exception." };
    UiaRect bounds {};
    CHECK(far_item->get_BoundingRectangle(&bounds) == E_OUTOFMEMORY);
    CHECK(diagnostics.count() == 0);
    model.out_of_memory = false;
    CHECK(far_item->get_BoundingRectangle(&bounds) == E_FAIL);
    CHECK(diagnostics.count() == 1);

    far_item->Release();
    root->Release();
}

TEST_CASE("A UIA entry point turns exceptions into HRESULTs at the COM boundary", "[win32][uia][exception-barrier]")
{
    // C++ 예외는 COM ABI를 넘을 수 없다 — 표면 배분이 던져도(주로 할당 실패)
    // provider가 HRESULT로 바꿔 답한다.
    throwing_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"confirm" }, luil::text_button_config { .text = u8"확인" }) };
    button->set_action(luil::ui_trigger::left_click, tagged_action(u8"confirm"));
    page->add(std::move(button));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const confirm { root->make_element_provider({ kind_item, u8"confirm" }) };

    const debug_output_counter diagnostics { L"The accessibility action threw an exception." };
    REQUIRE(confirm->Invoke() == E_OUTOFMEMORY);
    CHECK(diagnostics.count() == 0);
    host.out_of_memory = false;
    REQUIRE(confirm->Invoke() == E_FAIL);
    CHECK(diagnostics.count() == 1);

    confirm->Release();
    root->Release();
}

TEST_CASE("Each state change raises exactly one UIA event with the right word", "[win32][uia]")
{
    // 상태를 바꿔 가며 같은 화면을 두 번 짓는다 — frame마다 새 tree다.
    const auto make_state_tree = [](const bool checked, const float volume, const bool collapsed, const std::u8string_view note, const std::u8string_view selected) {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add(std::make_unique<luil::check_element>(luil::check_config {
            .owner = u8"alerts",
            .label = u8"알림",
            .checked = checked,
            .toggle = [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; },
        }));
        root->add(std::make_unique<luil::slider_element>(luil::ui_element_id { kind_item, u8"volume" }, luil::slider_config { .minimum = 0.0f, .maximum = 10.0f, .value = volume }));
        root->add(std::make_unique<luil::group_element>(luil::group_config { .owner = u8"advanced", .title = u8"고급", .collapsed = collapsed, .toggle = tagged_action(u8"advanced") }));
        root->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"hint" }, luil::label_config { .text = std::u8string { note } }));
        luil::list_config files {};
        files.owner = u8"files";
        files.items = { { .key = u8"a", .label = u8"가" }, { .key = u8"b", .label = u8"나" } };
        files.selected = std::u8string { selected };
        files.select = [](const std::u8string&) { return luil::input_action {}; };
        root->add(std::make_unique<luil::list_element>(std::move(files)));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f));
    };

    fake_uia_host host {};
    host.tree = make_state_tree(false, 3.0f, false, u8"안내", u8"a");
    const luil::access_snapshot before { luil::make_access_snapshot(*host.tree) };
    auto* const root { new luil::win32::uia_root_provider { host } };
    recording_event_sink sink {};
    sink.root = static_cast<IRawElementProviderSimple*>(root);
    root->set_event_sink_for_test(sink);

    host.tree = make_state_tree(true, 7.0f, true, u8"다른 안내", u8"b");
    root->announce_changes(luil::diff_access_snapshots(before, luil::make_access_snapshot(*host.tree)));

    // 변화 다섯에 이벤트 다섯 — 켬끔·범위 값·펼침·이름은 property, 새 고름은
    // ElementSelected다. 풀린 쪽(a)과 바뀌지 않은 요소는 아무 이벤트도 없다.
    REQUIRE(sink.records.size() == 5u);
    REQUIRE(sink.records[0].kind == u8"property");
    REQUIRE(sink.records[0].owner == u8"alerts");
    REQUIRE(sink.records[0].property == UIA_ToggleToggleStatePropertyId);
    REQUIRE(sink.records[0].old_number == static_cast<double>(ToggleState_Off));
    REQUIRE(sink.records[0].new_number == static_cast<double>(ToggleState_On));
    REQUIRE(sink.records[1].owner == u8"volume");
    REQUIRE(sink.records[1].property == UIA_RangeValueValuePropertyId);
    REQUIRE(sink.records[1].old_number == 3.0);
    REQUIRE(sink.records[1].new_number == 7.0);
    REQUIRE(sink.records[2].owner == u8"advanced");
    REQUIRE(sink.records[2].property == UIA_ExpandCollapseExpandCollapseStatePropertyId);
    REQUIRE(sink.records[2].old_number == static_cast<double>(ExpandCollapseState_Expanded));
    REQUIRE(sink.records[2].new_number == static_cast<double>(ExpandCollapseState_Collapsed));
    REQUIRE(sink.records[3].owner == u8"hint");
    REQUIRE(sink.records[3].property == UIA_NamePropertyId);
    REQUIRE(sink.records[3].old_text == L"안내");
    REQUIRE(sink.records[3].new_text == L"다른 안내");
    REQUIRE(sink.records[4].kind == u8"selected");
    REQUIRE(sink.records[4].owner == u8"b");

    // 같은 발행본을 다시 견주면 아무 이벤트도 없다.
    sink.records.clear();
    root->announce_changes(luil::diff_access_snapshots(luil::make_access_snapshot(*host.tree), luil::make_access_snapshot(*host.tree)));
    REQUIRE(sink.records.empty());

    root->Release();
}

TEST_CASE("Structure changes and focus reach the UIA sink once each", "[win32][uia]")
{
    const auto make_section_state = [](const bool collapsed, const bool with_extra) {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        auto confirm { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"confirm" }, luil::text_button_config { .text = u8"확인" }) };
        confirm->set_action(luil::ui_trigger::left_click, tagged_action(u8"confirm"));
        root->add(std::move(confirm));
        if (with_extra)
            root->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"extra" }, luil::label_config { .text = u8"둘" }));
        luil::group_config section { .owner = u8"advanced", .title = u8"고급", .collapsed = collapsed, .toggle = tagged_action(u8"advanced"), .content_height = 20.0f };
        root->add(
            std::make_unique<luil::group_element>(std::move(section), std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"nested" }, luil::label_config { .text = u8"안쪽" })));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f));
    };

    fake_uia_host host {};
    host.tree = make_section_state(false, false);
    auto* const root { new luil::win32::uia_root_provider { host } };
    recording_event_sink sink {};
    sink.root = static_cast<IRawElementProviderSimple*>(root);
    root->set_event_sink_for_test(sink);

    // 최상위에 요소가 들면 표면 root의 structure 하나다.
    const luil::access_snapshot narrow { luil::make_access_snapshot(*host.tree) };
    host.tree = make_section_state(false, true);
    root->announce_changes(luil::diff_access_snapshots(narrow, luil::make_access_snapshot(*host.tree)));
    REQUIRE(sink.records.size() == 1u);
    REQUIRE(sink.records.front().kind == u8"structure");
    REQUIRE(sink.records.front().owner == u8"");

    // 그룹이 접히면 펼침 property와 그 그룹의 structure가 하나씩이다.
    sink.records.clear();
    const luil::access_snapshot open { luil::make_access_snapshot(*host.tree) };
    host.tree = make_section_state(true, true);
    root->announce_changes(luil::diff_access_snapshots(open, luil::make_access_snapshot(*host.tree)));
    REQUIRE(sink.records.size() == 2u);
    REQUIRE(sink.records[0].kind == u8"property");
    REQUIRE(sink.records[0].property == UIA_ExpandCollapseExpandCollapseStatePropertyId);
    REQUIRE(sink.records[1].kind == u8"structure");
    REQUIRE(sink.records[1].owner == u8"advanced");

    // 초점 알림도 같은 창구를 지난다.
    sink.records.clear();
    root->announce_focus({ kind_item, u8"confirm" });
    REQUIRE(sink.records.size() == 1u);
    REQUIRE(sink.records.front().kind == u8"focus");
    REQUIRE(sink.records.front().owner == u8"confirm");

    // Invoke는 상태 변화가 아니라 대조로 알 수 없다 — 배분된 순간 Invoked
    // 하나가 난다.
    sink.records.clear();
    luil::win32::uia_element_provider* const confirm { root->make_element_provider({ kind_item, u8"confirm" }) };
    REQUIRE(confirm->Invoke() == S_OK);
    REQUIRE(sink.records.size() == 1u);
    REQUIRE(sink.records.front().kind == u8"invoked");
    REQUIRE(sink.records.front().owner == u8"confirm");

    confirm->Release();
    root->Release();
}

namespace {
    // 텍스트 칸 하나가 든 화면이다.
    // 문서는 u8"a가b😀c" — 1·3·1·4·1 byte라 문자 경계와 surrogate 쌍을 함께 잰다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_note_tree(luil::text_input_view value, const bool leaf = false)
    {
        auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        page->set_access_leaf(leaf);
        page->add(std::make_unique<luil::text_input_element>(luil::ui_element_id { kind_item, u8"note" }, std::move(value), luil::text_input_config { .placeholder = u8"메모" }));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    }

    // 글자 하나가 10 픽셀인 측정기다. 여러 줄 칸이 이것으로 접는다 (200 폭, 여백 7·7이면 한 줄에 18글자).
    [[nodiscard]] float fixed_glyph_width(const std::u8string_view text, float)
    {
        float width { 0.0f };
        for (const char8_t unit : text)
            if ((static_cast<unsigned int>(unit) & 0xC0u) != 0x80u)
                width += 10.0f;
        return width;
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_memo_tree(luil::text_input_view value, luil::text_area_config config = { .placeholder = u8"메모" })
    {
        auto memo { std::make_unique<luil::text_area_element>(luil::ui_element_id { kind_item, u8"memo" }, std::move(value), std::move(config)) };
        const luil::text_measurer measurer { fixed_glyph_width };
        memo->arrange({ .slot = { 0.0f, 0.0f, 200.0f, 100.0f }, .scale = 1.0f, .measurer = &measurer });
        return std::make_shared<const luil::ui_tree>(std::move(memo));
    }
    [[nodiscard]] std::wstring range_text(ITextRangeProvider& range, const int maximum_length = -1)
    {
        BSTR text { nullptr };
        REQUIRE(range.GetText(maximum_length, &text) == S_OK);
        REQUIRE(text != nullptr);
        std::wstring value { text, SysStringLen(text) };
        SysFreeString(text);
        return value;
    }

    [[nodiscard]] std::vector<std::wstring> visible_text(ITextProvider& provider)
    {
        SAFEARRAY* array {};
        REQUIRE(provider.GetVisibleRanges(&array) == S_OK);
        REQUIRE(array != nullptr);
        LONG last {};
        REQUIRE(SafeArrayGetUBound(array, 1, &last) == S_OK);
        std::vector<std::wstring> result {};
        for (LONG index {}; index <= last; ++index)
        {
            ITextRangeProvider* range {};
            REQUIRE(SafeArrayGetElement(array, &index, &range) == S_OK);
            result.push_back(range_text(*range));
            range->Release();
        }
        REQUIRE(SafeArrayDestroy(array) == S_OK);
        return result;
    }
}

TEST_CASE("Visible text ranges follow the single line caret scroll and the composing document", "[win32][uia]")
{
    fake_uia_host host {};
    const luil::ui_element_id id { kind_item, u8"field" };
    luil::text_input_view value {};
    value.text = u8"old";
    value.composing = true;
    value.composition_text = u8"가나다라마바";
    value.composition_caret = value.composition_text.size();
    auto field { std::make_unique<luil::text_input_element>(id, std::move(value), luil::text_input_config {}) };
    const luil::text_measurer measure { fixed_glyph_width };
    field->arrange({ .slot = { 0.0f, 0.0f, 54.0f, 30.0f }, .measurer = &measure });
    host.tree = std::make_shared<const luil::ui_tree>(std::move(field));
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const provider { root->make_element_provider(id) };
    REQUIRE(visible_text(*provider) == std::vector<std::wstring> { L"다라마바" });
    host.viewport = luil::rect_f { 8.0f, 0.0f, 10.0f, 20.0f };
    REQUIRE(visible_text(*provider) == std::vector<std::wstring> { L"다라" });
    provider->Release();
    root->Release();
}

TEST_CASE("Visible text ranges clip each row and preserve offsets across popup scrolling and wrapping", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_memo_tree({ .text = u8"abcdef\r\nUVWXYZ", .caret = 0 });
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const provider { root->make_element_provider({ kind_item, u8"memo" }) };
    host.viewport = luil::rect_f { 17.5f, 0.0f, 19.0f, 100.0f };
    REQUIRE(visible_text(*provider) == std::vector<std::wstring> { L"bc", L"VW" });
    host.content_offset_y = 23;
    host.viewport = luil::rect_f { 0.0f, 0.0f, 200.0f, 17.0f };
    REQUIRE(visible_text(*provider) == std::vector<std::wstring> { L"UVWXYZ" });
    host.tree = make_memo_tree({ .text = u8"aaaa bbbb cccc dddd eeee\nff", .caret = 0 });
    REQUIRE(visible_text(*provider) == std::vector<std::wstring> { L"dddd eeee\n" });
    host.content_offset_y = 300;
    REQUIRE(visible_text(*provider) == std::vector<std::wstring> { L"" });
    luil::text_area_config config {};
    config.wrap = false;
    config.scroll = [](float) { return luil::input_action {}; };
    config.scroll_offset = 18.0f;
    config.scroll_horizontal = config.scroll;
    config.scroll_x = 20.0f;
    host.content_offset_y = 0;
    host.viewport = luil::rect_f { 8.0f, 6.0f, 15.0f, 12.0f };
    host.tree = make_memo_tree({ .text = u8"012345678901234567890123456789\nabe\u0301fg\n2\n3\n4\n5\n6\n7" }, std::move(config));
    REQUIRE(visible_text(*provider) == std::vector<std::wstring> { L"e\u0301" });
    provider->Release();
    root->Release();
}

TEST_CASE("A wired text box serves the Text pattern from its published document", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_note_tree({ .text = u8"a가b😀c", .caret = 5, .anchor = 1 });
    host.text_target = static_cast<luil::text_input_target>(7);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const note { root->make_element_provider({ kind_item, u8"note" }) };

    // 문서를 내주는 텍스트 칸이 Text 패턴을 내건다.
    IUnknown* pattern { nullptr };
    REQUIRE(note->GetPatternProvider(UIA_TextPatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    ITextProvider* text { nullptr };
    REQUIRE(pattern->QueryInterface(__uuidof(ITextProvider), reinterpret_cast<void**>(&text)) == S_OK);

    SupportedTextSelection selection_kind { SupportedTextSelection_None };
    REQUIRE(text->get_SupportedTextSelection(&selection_kind) == S_OK);
    REQUIRE(selection_kind == SupportedTextSelection_Single);

    // 문서 전체를 읽는다.
    ITextRangeProvider* document { nullptr };
    REQUIRE(text->get_DocumentRange(&document) == S_OK);
    REQUIRE(document != nullptr);
    REQUIRE(range_text(*document) == L"a가b😀c");

    // 지금 선택은 anchor 1 ~ caret 5다 — "가b".
    SAFEARRAY* selection { nullptr };
    REQUIRE(text->GetSelection(&selection) == S_OK);
    REQUIRE(selection != nullptr);
    LONG index { 0 };
    IUnknown* selected_unknown { nullptr };
    REQUIRE(SafeArrayGetElement(selection, &index, &selected_unknown) == S_OK);
    auto* const selected { static_cast<luil::win32::uia_text_range_provider*>(static_cast<ITextRangeProvider*>(selected_unknown)) };
    REQUIRE(selected->begin_offset() == 1u);
    REQUIRE(selected->end_offset() == 5u);
    REQUIRE(range_text(*selected) == L"가b");
    selected_unknown->Release();
    static_cast<void>(SafeArrayDestroy(selection));

    // caret range를 편집으로 옮긴다 — Select는 TSF와 같은 편집 파이프라인
    // (place_caret)을 탄다. SetFocus 뒤의 편집이 이 길로 선다.
    ITextRangeProvider* moved_range { nullptr };
    REQUIRE(document->Clone(&moved_range) == S_OK);
    REQUIRE(moved_range->Select() == S_OK);
    REQUIRE(host.edits.size() == 2u);
    REQUIRE(host.edits[0].command == luil::text::text_edit_command::place_caret);
    REQUIRE(host.edits[0].target == *host.text_target);
    REQUIRE(host.edits[0].offset == 0u);
    REQUIRE(host.edits[0].extend == false);
    REQUIRE(host.edits[1].command == luil::text::text_edit_command::place_caret);
    REQUIRE(host.edits[1].offset == 10u);
    REQUIRE(host.edits[1].extend == true);

    moved_range->Release();
    document->Release();
    text->Release();
    pattern->Release();
    note->Release();
    root->Release();
}

TEST_CASE("Text ranges walk characters, not bytes, across a surrogate pair", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_note_tree({ .text = u8"a가b😀c", .caret = 0, .anchor = 0 });
    host.text_target = static_cast<luil::text_input_target>(7);
    host.text_offset = 10;
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const note { root->make_element_provider({ kind_item, u8"note" }) };

    // 좌표 질의는 표면이 옮긴 offset의 빈 구간이다.
    ITextRangeProvider* caret_range { nullptr };
    REQUIRE(note->RangeFromPoint(UiaPoint { 0.0, 0.0 }, &caret_range) == S_OK);
    auto* const walker { static_cast<luil::win32::uia_text_range_provider*>(caret_range) };
    REQUIRE(walker->begin_offset() == 10u);
    REQUIRE(walker->end_offset() == 10u);

    // 문자 단위 걷기는 byte가 아니라 codepoint다 — 😀(4 byte)이 한 걸음이다.
    int moved { 0 };
    REQUIRE(caret_range->Move(TextUnit_Character, -2, &moved) == S_OK);
    REQUIRE(moved == -2);
    REQUIRE(walker->begin_offset() == 5u);
    REQUIRE(caret_range->ExpandToEnclosingUnit(TextUnit_Character) == S_OK);
    REQUIRE(walker->begin_offset() == 5u);
    REQUIRE(walker->end_offset() == 9u);
    REQUIRE(range_text(*caret_range) == L"😀");
    // 잘라서 surrogate 쌍의 앞쪽만 남기지 않는다.
    REQUIRE(range_text(*caret_range, 1).empty());

    // 지원하지 않는 단위(낱말)는 다음 큰 단위(문서)로 물러선다.
    REQUIRE(caret_range->ExpandToEnclosingUnit(TextUnit_Word) == S_OK);
    REQUIRE(walker->begin_offset() == 0u);
    REQUIRE(walker->end_offset() == 10u);

    // 구간 찾기는 대소문자를 접는다 (case-fold-design.md). 없는 글은 빈 답이다.
    ITextRangeProvider* found { nullptr };
    BSTR needle { SysAllocString(L"B") };
    REQUIRE(caret_range->FindText(needle, FALSE, TRUE, &found) == S_OK);
    SysFreeString(needle);
    REQUIRE(found != nullptr);
    REQUIRE(range_text(*found) == L"b");
    found->Release();
    found = nullptr;
    needle = SysAllocString(L"없다");
    REQUIRE(caret_range->FindText(needle, FALSE, FALSE, &found) == S_OK);
    SysFreeString(needle);
    REQUIRE(found == nullptr);

    caret_range->Release();
    note->Release();
    root->Release();
}

TEST_CASE("Text range search folds case beyond ASCII and answers the original span", "[win32][uia][case-fold]")
{
    fake_uia_host host {};
    // ſ(U+017F, 2 byte)는 s(1 byte)로 접힌다. 찾은 구간은 원문 바이트 구간이어야 한다.
    host.tree = make_note_tree({ .text = u8"Éclair maſter", .caret = 0, .anchor = 0 });
    host.text_target = static_cast<luil::text_input_target>(7);
    host.text_offset = 0;
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const note { root->make_element_provider({ kind_item, u8"note" }) };
    ITextRangeProvider* whole { nullptr };
    REQUIRE(note->RangeFromPoint(UiaPoint { 0.0, 0.0 }, &whole) == S_OK);
    REQUIRE(whole->ExpandToEnclosingUnit(TextUnit_Document) == S_OK);

    const auto find = [&whole](const wchar_t* text, const BOOL ignore_case) {
        ITextRangeProvider* found { nullptr };
        BSTR needle { SysAllocString(text) };
        REQUIRE(whole->FindText(needle, FALSE, ignore_case, &found) == S_OK);
        SysFreeString(needle);
        std::wstring result {};
        if (found != nullptr)
        {
            result = range_text(*found);
            found->Release();
        }
        return result;
    };
    REQUIRE(find(L"éCL", TRUE) == L"Écl");
    REQUIRE(find(L"MASTER", TRUE) == L"maſter");
    // 대소문자를 가리면 그대로 비교한다.
    REQUIRE(find(L"éCL", FALSE).empty());

    whole->Release();
    note->Release();
    root->Release();
}

TEST_CASE("A text range asks the surface for its screen bounds", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_note_tree({ .text = u8"a가b😀c", .caret = 5, .anchor = 1 });
    host.text_target = static_cast<luil::text_input_target>(7);
    host.text_span = RECT { 10, 20, 110, 40 };
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const note { root->make_element_provider({ kind_item, u8"note" }) };

    ITextRangeProvider* document { nullptr };
    {
        ITextProvider* text { nullptr };
        REQUIRE(note->QueryInterface(__uuidof(ITextProvider), reinterpret_cast<void**>(&text)) == S_OK);
        REQUIRE(text->GetSelection(nullptr) == E_POINTER);
        SAFEARRAY* selection { nullptr };
        REQUIRE(text->GetSelection(&selection) == S_OK);
        LONG index { 0 };
        IUnknown* selected { nullptr };
        REQUIRE(SafeArrayGetElement(selection, &index, &selected) == S_OK);
        REQUIRE(selected->QueryInterface(__uuidof(ITextRangeProvider), reinterpret_cast<void**>(&document)) == S_OK);
        selected->Release();
        static_cast<void>(SafeArrayDestroy(selection));
        text->Release();
    }

    // 화면 사각형은 표면의 몫이다 — 같은 문서와 같은 구간이 그대로 넘어간다.
    SAFEARRAY* rectangles { nullptr };
    REQUIRE(document->GetBoundingRectangles(&rectangles) == S_OK);
    REQUIRE(rectangles != nullptr);
    REQUIRE(host.spanned_document == u8"a가b😀c");
    REQUIRE(host.spanned_begin == 1u);
    REQUIRE(host.spanned_end == 5u);
    double values[4] { 0.0, 0.0, 0.0, 0.0 };
    for (LONG index = 0; index < 4; ++index)
        REQUIRE(SafeArrayGetElement(rectangles, &index, &values[index]) == S_OK);
    REQUIRE(values[0] == 10.0);
    REQUIRE(values[1] == 20.0);
    REQUIRE(values[2] == 100.0);
    REQUIRE(values[3] == 20.0);
    static_cast<void>(SafeArrayDestroy(rectangles));

    document->Release();
    note->Release();
    root->Release();
}

TEST_CASE("While composing, the Text pattern reads the composition document", "[win32][uia]")
{
    // 조합 중의 정본은 화면에 보이는 그 글이다 — TSF가 같은 원천에서 같은
    // 문서를 본다. 선택은 조합 caret 하나로 접힌다 (IME가 문서를 소유한다).
    fake_uia_host host {};
    luil::text_input_view value {};
    value.text = u8"토";
    value.caret = 3;
    value.anchor = 3;
    value.composing = true;
    value.composition_text = u8"토스";
    value.composition_caret = 6;
    host.tree = make_note_tree(std::move(value));
    host.text_target = static_cast<luil::text_input_target>(7);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const note { root->make_element_provider({ kind_item, u8"note" }) };

    ITextProvider* text { nullptr };
    REQUIRE(note->QueryInterface(__uuidof(ITextProvider), reinterpret_cast<void**>(&text)) == S_OK);
    ITextRangeProvider* document { nullptr };
    REQUIRE(text->get_DocumentRange(&document) == S_OK);
    REQUIRE(range_text(*document) == L"토스");

    SAFEARRAY* selection { nullptr };
    REQUIRE(text->GetSelection(&selection) == S_OK);
    LONG index { 0 };
    IUnknown* selected_unknown { nullptr };
    REQUIRE(SafeArrayGetElement(selection, &index, &selected_unknown) == S_OK);
    auto* const selected { static_cast<luil::win32::uia_text_range_provider*>(static_cast<ITextRangeProvider*>(selected_unknown)) };
    REQUIRE(selected->begin_offset() == 6u);
    REQUIRE(selected->end_offset() == 6u);
    selected_unknown->Release();
    static_cast<void>(SafeArrayDestroy(selection));

    // Value 패턴의 값은 여전히 확정 글이다 — 조합 글은 아직 사용자의 글이 아니다.
    BSTR committed { nullptr };
    REQUIRE(note->get_Value(&committed) == S_OK);
    REQUIRE(std::wstring { committed, SysStringLen(committed) } == L"토");
    SysFreeString(committed);

    document->Release();
    text->Release();
    note->Release();
    root->Release();
}

TEST_CASE("Writing a value routes through the shared edit pipeline", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_note_tree({ .text = u8"메모", .caret = 0, .anchor = 0 });
    host.text_target = static_cast<luil::text_input_target>(7);
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const note { root->make_element_provider({ kind_item, u8"note" }) };

    // 편집 대상이 이어진 칸은 더 이상 읽기 전용이 아니다.
    BOOL read_only { TRUE };
    REQUIRE(note->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == FALSE);

    // 쓰기는 TSF가 확정 글을 넣는 그 길(replace_all)이다.
    REQUIRE(note->SetValue(L"바꾼 글") == S_OK);
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits.front().command == luil::text::text_edit_command::replace_all);
    REQUIRE(host.edits.front().target == *host.text_target);
    REQUIRE(host.edits.front().whole_value);
    REQUIRE(host.edits.front().text == u8"바꾼 글");
    REQUIRE(host.edits.front().offset == host.edits.front().text.size());

    // 편집 대상이 없으면 읽기 전용으로 보고 set-value 요청을 거절한다.
    host.text_target.reset();
    host.edits.clear();
    REQUIRE(note->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == TRUE);
    REQUIRE(note->SetValue(L"안 된다") == E_ACCESSDENIED);
    REQUIRE(host.edits.empty());

    note->Release();
    root->Release();
}

TEST_CASE("A detached UIA provider answers that elements are gone", "[win32][uia]")
{
    fake_uia_host host {};
    host.tree = make_page_tree();
    host.focus = { kind_item, u8"confirm" };
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const button { root->make_element_provider({ kind_item, u8"confirm" }) };

    root->detach();

    VARIANT value {};
    REQUIRE(button->GetPropertyValue(UIA_NamePropertyId, &value) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    IRawElementProviderFragment* fragment { nullptr };
    REQUIRE(button->Navigate(NavigateDirection_Parent, &fragment) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    REQUIRE(root->Navigate(NavigateDirection_FirstChild, &fragment) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    REQUIRE(root->GetFocus(&fragment) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));

    button->Release();
    root->Release();
}

namespace {
    // 다중 선택 목록이 앱에 보낸 선택 명령이다.
    struct selection_intent
    {
        std::u8string command {};
        std::u8string key {};
    };

    // 여섯 줄짜리 다중 선택 가상 목록이다. 고른 키들은 앱 상태라 test가 명령을 받아 다시 짓는다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_multiple_selection_tree(std::vector<std::u8string> selection)
    {
        luil::virtual_list_config config {};
        config.owner = u8"files";
        config.row_height = 20.0f;
        for (const char8_t* const key : { u8"a", u8"b", u8"c", u8"d", u8"e", u8"f" })
            config.items.push_back({ key, key });
        config.multiple_selection = true;
        config.selection = std::move(selection);
        config.select = [](const std::u8string& key) { return luil::make_app_action(selection_intent { u8"select", key }); };
        config.add_to_selection = [](const std::u8string& key) { return luil::make_app_action(selection_intent { u8"add", key }); };
        config.remove_from_selection = [](const std::u8string& key) { return luil::make_app_action(selection_intent { u8"remove", key }); };
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f));
    }

    // 표면이 받은 선택 명령들을 앱처럼 고른 키들에 적용한다.
    void apply_selection(fake_uia_host& host, std::vector<std::u8string>& selection)
    {
        for (const luil::input_action& action : host.dispatched)
        {
            const auto* const message { std::get_if<luil::app_message>(&action) };
            REQUIRE(message != nullptr);
            const auto* const intent { message->get<selection_intent>() };
            REQUIRE(intent != nullptr);
            if (intent->command == u8"select")
                selection = { intent->key };
            else if (intent->command == u8"add")
                selection.push_back(intent->key);
            else
                std::erase(selection, intent->key);
        }
        host.dispatched.clear();
        host.tree = make_multiple_selection_tree(selection);
    }

    [[nodiscard]] std::vector<std::u8string> read_selection(luil::win32::uia_element_provider& list)
    {
        SAFEARRAY* array { nullptr };
        REQUIRE(list.GetSelection(&array) == S_OK);
        REQUIRE(array != nullptr);
        LONG lower { 0 };
        LONG upper { -1 };
        REQUIRE(SafeArrayGetLBound(array, 1, &lower) == S_OK);
        REQUIRE(SafeArrayGetUBound(array, 1, &upper) == S_OK);
        std::vector<std::u8string> owners {};
        for (LONG index = lower; index <= upper; ++index)
        {
            IUnknown* item { nullptr };
            REQUIRE(SafeArrayGetElement(array, &index, &item) == S_OK);
            // 행 자리표의 owner는 `목록 owner + U+001F + 키`다 (`virtual_list_row_id`). 키만 읽는다.
            const std::u8string& owner { static_cast<luil::win32::uia_element_provider*>(static_cast<IRawElementProviderSimple*>(item))->element_id().owner };
            owners.push_back(owner.substr(owner.find(u8'\u001f') + 1u));
            item->Release();
        }
        static_cast<void>(SafeArrayDestroy(array));
        return owners;
    }
}

TEST_CASE("A multiple selection list adds three rows, removes one and reads the rest back", "[win32][uia][multi-select]")
{
    fake_uia_host host {};
    std::vector<std::u8string> selection {};
    host.tree = make_multiple_selection_tree(selection);
    auto* const root { new luil::win32::uia_root_provider { host } };
    recording_event_sink sink {};
    sink.root = root;
    root->set_event_sink_for_test(sink);

    luil::win32::uia_element_provider* const list { root->make_element_provider({ luil::ui_element_kind::virtual_list, u8"files" }) };
    BOOL multiple { FALSE };
    REQUIRE(list->get_CanSelectMultiple(&multiple) == S_OK);
    REQUIRE(multiple == TRUE);
    BOOL required { TRUE };
    REQUIRE(list->get_IsSelectionRequired(&required) == S_OK);
    REQUIRE(required == FALSE);
    REQUIRE(read_selection(*list).empty());

    // 셋을 더한다. 각 더하기가 앱의 명령으로 간다.
    const auto row = [root](const char8_t* const key) { return root->make_element_provider(luil::virtual_list_row_id(u8"files", key)); };
    for (const char8_t* const key : { u8"b", u8"d", u8"e" })
    {
        luil::win32::uia_element_provider* const item { row(key) };
        REQUIRE(item->AddToSelection() == S_OK);
        item->Release();
    }
    REQUIRE(host.dispatched.size() == 3u);
    luil::access_snapshot before { luil::make_access_snapshot(*host.tree) };
    apply_selection(host, selection);
    root->announce_changes(luil::diff_access_snapshots(before, luil::make_access_snapshot(*host.tree)));
    REQUIRE(read_selection(*list) == std::vector<std::u8string> { u8"b", u8"d", u8"e" });
    REQUIRE(sink.records.size() == 3u);
    for (const recording_event_sink::record& record : sink.records)
        REQUIRE(record.kind == u8"added");
    sink.records.clear();

    // 이미 골라진 것을 더하는 것은 할 일이 없다 (명령이 나가지 않는다).
    luil::win32::uia_element_provider* const d { row(u8"d") };
    REQUIRE(d->AddToSelection() == S_OK);
    REQUIRE(host.dispatched.empty());
    BOOL selected { FALSE };
    REQUIRE(d->get_IsSelected(&selected) == S_OK);
    REQUIRE(selected == TRUE);

    // 하나를 뺀다.
    REQUIRE(d->RemoveFromSelection() == S_OK);
    REQUIRE(host.dispatched.size() == 1u);
    before = luil::make_access_snapshot(*host.tree);
    apply_selection(host, selection);
    root->announce_changes(luil::diff_access_snapshots(before, luil::make_access_snapshot(*host.tree)));
    REQUIRE(read_selection(*list) == std::vector<std::u8string> { u8"b", u8"e" });
    REQUIRE(sink.records.size() == 1u);
    REQUIRE(sink.records[0].kind == u8"removed");
    REQUIRE(sink.records[0].owner == luil::virtual_list_row_id(u8"files", u8"d").owner);
    sink.records.clear();
    // 골라지지 않은 것을 빼는 것은 할 일이 없다.
    REQUIRE(d->RemoveFromSelection() == S_OK);
    REQUIRE(host.dispatched.empty());
    d->Release();

    // 이미 골라진 것을 Select하면 "이것 하나만"이라 앱에 간다.
    luil::win32::uia_element_provider* const e { row(u8"e") };
    REQUIRE(e->Select() == S_OK);
    REQUIRE(host.dispatched.size() == 1u);
    before = luil::make_access_snapshot(*host.tree);
    apply_selection(host, selection);
    root->announce_changes(luil::diff_access_snapshots(before, luil::make_access_snapshot(*host.tree)));
    REQUIRE(read_selection(*list) == std::vector<std::u8string> { u8"e" });
    REQUIRE(sink.records.size() == 1u);
    REQUIRE(sink.records[0].kind == u8"selected");
    REQUIRE(sink.records[0].owner == luil::virtual_list_row_id(u8"files", u8"e").owner);
    e->Release();

    list->Release();
    root->Release();
}

TEST_CASE("Rows of a multiple selection list without add or remove messages refuse them", "[win32][uia][multi-select]")
{
    fake_uia_host host {};
    luil::virtual_list_config config {};
    config.owner = u8"files";
    config.items = { { u8"a", u8"a" }, { u8"b", u8"b" } };
    config.multiple_selection = true;
    config.selection = { u8"a" };
    config.select = [](const std::u8string& key) { return luil::make_app_action(selection_intent { u8"select", key }); };
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    luil::win32::uia_element_provider* const a { root->make_element_provider(luil::virtual_list_row_id(u8"files", u8"a")) };
    luil::win32::uia_element_provider* const b { root->make_element_provider(luil::virtual_list_row_id(u8"files", u8"b")) };
    // 앱이 받지 않는 명령은 지금처럼 무효다. 클릭(뒤집기)으로 대신하지 않는다.
    REQUIRE(b->AddToSelection() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION));
    REQUIRE(a->RemoveFromSelection() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION));
    REQUIRE(host.dispatched.empty());

    b->Release();
    a->Release();
    root->Release();
}

TEST_CASE("An element standing in for a child window hosts it and overrides it", "[win32][uia][webview]")
{
    // 합성 호스팅의 WebView2는 페이지의 UIA tree를 크기 0의 자식 창 가지로 내준다. 자리표 요소가 그 창의 host가 되고
    // 창 root가 그 창 자리에 자리표를 내세워야 페이지가 자리표의 자식으로 한 번만 선다.
    // UIA가 host provider를 만들려면 실제 창이 있어야 한다 — 보이지 않는 message-only 창이면 된다.
    const HWND window { CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr) };
    REQUIRE(window != nullptr);
    fake_uia_host host {};
    host.tree = make_page_tree();
    host.embedding = { kind_item, u8"confirm" };
    host.embedded_window = window;
    auto* const root { new luil::win32::uia_root_provider { host } };

    luil::win32::uia_element_provider* const slot { root->make_element_provider(host.embedding) };
    // 그 창의 기본 provider를 덮는다고 밝힌다. 밝히지 않으면 UIA3 client가 그 가지에서 나오는 길을 끝없이 돈다.
    ProviderOptions options {};
    REQUIRE(slot->get_ProviderOptions(&options) == S_OK);
    REQUIRE((options & ProviderOptions_OverrideProvider) != 0);
    IRawElementProviderSimple* hosted { nullptr };
    REQUIRE(slot->get_HostRawElementProvider(&hosted) == S_OK);
    REQUIRE(hosted != nullptr);
    hosted->Release();

    // 다른 요소는 지금처럼 host가 없고 덮지도 않는다.
    luil::win32::uia_element_provider* const label { root->make_element_provider({ kind_item, u8"hint" }) };
    REQUIRE(label->get_ProviderOptions(&options) == S_OK);
    REQUIRE((options & ProviderOptions_OverrideProvider) == 0);
    REQUIRE(label->get_HostRawElementProvider(&hosted) == S_OK);
    REQUIRE(hosted == nullptr);

    // 창 root는 그 창 자리에 자리표 자신을 내세운다.
    IRawElementProviderSimple* overridden { nullptr };
    REQUIRE(root->GetOverrideProviderForHwnd(window, &overridden) == S_OK);
    REQUIRE(overridden != nullptr);
    REQUIRE(static_cast<luil::win32::uia_element_provider*>(overridden)->element_id() == host.embedding);
    overridden->Release();
    // 모르는 창은 기본 provider대로 선다.
    REQUIRE(root->GetOverrideProviderForHwnd(GetDesktopWindow(), &overridden) == S_OK);
    REQUIRE(overridden == nullptr);
    // 그 요소가 tree에 없으면 대신 서지 않는다.
    host.embedding = { kind_item, u8"gone" };
    REQUIRE(root->GetOverrideProviderForHwnd(window, &overridden) == S_OK);
    REQUIRE(overridden == nullptr);

    label->Release();
    slot->Release();
    root->Release();
    DestroyWindow(window);
}

TEST_CASE("Text ranges of a text area walk its wrapped screen lines and its paragraphs", "[win32][uia]")
{
    // 화면 줄은 "aaaa bbbb cccc "(넘겨 접음) · "dddd eeee\n" · "ff"이고, 문단은 줄 바꿈으로만 나뉜다.
    fake_uia_host host {};
    host.tree = make_memo_tree({ .text = u8"aaaa bbbb cccc dddd eeee\nff", .caret = 0, .anchor = 0 });
    host.text_target = static_cast<luil::text_input_target>(7);
    host.text_offset = 17;
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const memo { root->make_element_provider({ kind_item, u8"memo" }) };

    ITextRangeProvider* range { nullptr };
    REQUIRE(memo->RangeFromPoint(UiaPoint { 0.0, 0.0 }, &range) == S_OK);
    auto* const walker { static_cast<luil::win32::uia_text_range_provider*>(range) };

    // 줄 단위는 넘겨 접은 화면 줄이다. 줄 바꿈은 그 줄의 끝에 붙는다.
    REQUIRE(range->ExpandToEnclosingUnit(TextUnit_Line) == S_OK);
    REQUIRE(walker->begin_offset() == 15u);
    REQUIRE(walker->end_offset() == 25u);
    REQUIRE(range_text(*range) == L"dddd eeee\n");
    int moved { 0 };
    REQUIRE(range->Move(TextUnit_Line, -1, &moved) == S_OK);
    REQUIRE(moved == -1);
    REQUIRE(range_text(*range) == L"aaaa bbbb cccc ");
    // 끝을 넘겨 옮기면 마지막 줄에 멈추고, 옮긴 만큼만 답한다.
    REQUIRE(range->Move(TextUnit_Line, 5, &moved) == S_OK);
    REQUIRE(moved == 2);
    REQUIRE(range_text(*range) == L"ff");

    // 낱말은 지원하지 않아 다음 큰 단위인 줄로 물러선다.
    REQUIRE(range->Move(TextUnit_Line, -2, &moved) == S_OK);
    REQUIRE(range->ExpandToEnclosingUnit(TextUnit_Word) == S_OK);
    REQUIRE(range_text(*range) == L"aaaa bbbb cccc ");

    // 문단은 줄 바꿈으로 나뉜다 — 접은 두 화면 줄이 한 문단이다.
    REQUIRE(range->ExpandToEnclosingUnit(TextUnit_Paragraph) == S_OK);
    REQUIRE(range_text(*range) == L"aaaa bbbb cccc dddd eeee\n");
    REQUIRE(range->Move(TextUnit_Paragraph, 1, &moved) == S_OK);
    REQUIRE(moved == 1);
    REQUIRE(range_text(*range) == L"ff");

    // 끝점을 줄 경계 하나씩 옮긴다.
    ITextRangeProvider* caret { nullptr };
    host.text_offset = 3;
    REQUIRE(memo->RangeFromPoint(UiaPoint { 0.0, 0.0 }, &caret) == S_OK);
    REQUIRE(caret->MoveEndpointByUnit(TextPatternRangeEndpoint_End, TextUnit_Line, 2, &moved) == S_OK);
    REQUIRE(moved == 2);
    REQUIRE(range_text(*caret) == L"a bbbb cccc dddd eeee\n");
    REQUIRE(caret->MoveEndpointByUnit(TextPatternRangeEndpoint_Start, TextUnit_Line, -1, &moved) == S_OK);
    REQUIRE(moved == -1);
    REQUIRE(range_text(*caret) == L"aaaa bbbb cccc dddd eeee\n");

    caret->Release();
    range->Release();
    memo->Release();
    root->Release();
}

namespace {
    struct long_list_intent
    {
        std::u8string command {};
        std::u8string key {};
        float delta { 0.0f };
    };

    // 천 줄짜리 다중 선택 목록이다. 다섯 줄마다 하나가 골라져 있다 (모두 이백 줄 — 창 밖에 짓는 한계보다 많다).
    // 창은 이백 픽셀이라 지어지는 행은 흘린 자리 근처의 열 줄 남짓과 창에 가까운 고른 행뿐이다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_long_list_tree(const float scroll_offset = 0.0f, const bool leaf = false)
    {
        luil::virtual_list_config config {};
        config.owner = u8"files";
        config.row_height = 20.0f;
        config.scroll_offset = scroll_offset;
        for (std::size_t index = 0; index < 1000u; ++index)
            config.items.push_back({ numbered_owner(u8"item", index), numbered_owner(u8"item", index) });
        config.multiple_selection = true;
        for (std::size_t index = 0; index < 1000u; index += 5u)
            config.selection.push_back(numbered_owner(u8"item", index));
        config.select = [](const std::u8string& key) { return luil::make_app_action(long_list_intent { u8"select", key }); };
        config.add_to_selection = [](const std::u8string& key) { return luil::make_app_action(long_list_intent { u8"add", key }); };
        config.scroll = [](const float delta) { return luil::make_app_action(long_list_intent { u8"scroll", {}, delta }); };
        auto list { std::make_unique<luil::virtual_list_element>(std::move(config)) };
        list->set_access_leaf(leaf);
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(list), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f));
    }

    [[nodiscard]] const long_list_intent& dispatched_long_list(const fake_uia_host& host)
    {
        REQUIRE(host.dispatched.size() == 1u);
        const auto* const message { std::get_if<luil::app_message>(&host.dispatched.front()) };
        REQUIRE(message != nullptr);
        const auto* const intent { message->get<long_list_intent>() };
        REQUIRE(intent != nullptr);
        return *intent;
    }

    // 목록의 ItemContainer로 찾은 항목이다. 없으면 nullptr다.
    [[nodiscard]] luil::win32::uia_element_provider* find_item(luil::win32::uia_element_provider& list, luil::win32::uia_element_provider* const after, const PROPERTYID property, const VARIANT& value)
    {
        IRawElementProviderSimple* found { nullptr };
        REQUIRE(list.FindItemByProperty(after, property, value, &found) == S_OK);
        return static_cast<luil::win32::uia_element_provider*>(found);
    }

    [[nodiscard]] VARIANT text_variant(const wchar_t* const text)
    {
        VARIANT value {};
        value.vt = VT_BSTR;
        value.bstrVal = SysAllocString(text);
        return value;
    }

    [[nodiscard]] VARIANT bool_variant(const bool state)
    {
        VARIANT value {};
        value.vt = VT_BOOL;
        value.boolVal = state ? VARIANT_TRUE : VARIANT_FALSE;
        return value;
    }

    [[nodiscard]] int read_int_property(luil::win32::uia_element_provider& provider, const PROPERTYID property)
    {
        VARIANT value {};
        REQUIRE(provider.GetPropertyValue(property, &value) == S_OK);
        REQUIRE(value.vt == VT_I4);
        return static_cast<int>(value.lVal);
    }

    [[nodiscard]] bool serves_pattern(luil::win32::uia_element_provider& provider, const PATTERNID pattern)
    {
        IUnknown* served { nullptr };
        REQUIRE(provider.GetPatternProvider(pattern, &served) == S_OK);
        if (served == nullptr)
            return false;
        served->Release();
        return true;
    }
}

TEST_CASE("A grid cell keeps its keys and column header after sorting a virtual table", "[win32][uia][grid]")
{
    const auto table = [](const bool reordered, const std::size_t count) {
        luil::table_config config {};
        config.owner = u8"review";
        config.columns = { { u8"path", u8"Path", 90.0f }, { u8"size", u8"Size", 90.0f } };
        config.rows.row_height = 20.0f;
        config.rows.multiple_selection = true;
        config.rows.selection = { u8"row900" };
        config.rows.scroll = [](const float delta) { return luil::make_app_action(long_list_intent { u8"scroll", {}, delta }); };
        for (std::size_t index { 0 }; index < count; ++index)
            config.rows.items.push_back({ numbered_owner(u8"row", index), u8"entry" });
        if (reordered)
        {
            std::swap(config.columns[0], config.columns[1]);
            std::swap(config.rows.items[0], config.rows.items[900]);
        }
        config.cell_text = [](const luil::virtual_list_item& item, std::size_t, const luil::table_column& column) { return item.key + u8"/" + column.key; };
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::table_element>(std::move(config)), { 0.0f, 0.0f, 240.0f, 180.0f }, 1.0f));
    };
    fake_uia_host host {};
    host.tree = table(false, 1000u);
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const grid { root->make_element_provider({ luil::ui_element_kind::virtual_list, u8"review" }) };
    REQUIRE(serves_pattern(*grid, UIA_GridPatternId));
    REQUIRE(serves_pattern(*grid, UIA_TablePatternId));
    int value {};
    REQUIRE(grid->get_RowCount(&value) == S_OK);
    REQUIRE(value == 1000);
    REQUIRE(grid->get_ColumnCount(&value) == S_OK);
    REQUIRE(value == 2);
    IRawElementProviderSimple* raw {};
    REQUIRE(grid->GetItem(-1, 1, &raw) == E_INVALIDARG);
    REQUIRE(grid->GetItem(900, 1, &raw) == S_OK);
    auto* const cell { static_cast<luil::win32::uia_element_provider*>(raw) };
    REQUIRE(serves_pattern(*cell, UIA_GridItemPatternId));
    REQUIRE(serves_pattern(*cell, UIA_TableItemPatternId));
    REQUIRE(read_text_property(*cell, UIA_NamePropertyId) == L"row900/size");
    SAFEARRAY* headers {};
    REQUIRE(cell->GetColumnHeaderItems(&headers) == S_OK);
    LONG at {};
    IRawElementProviderSimple* header {};
    REQUIRE(SafeArrayGetElement(headers, &at, &header) == S_OK);
    REQUIRE(read_text_property(*static_cast<luil::win32::uia_element_provider*>(header), UIA_NamePropertyId) == L"Size");
    header->Release();
    SafeArrayDestroy(headers);
    REQUIRE(cell->Realize() == S_OK);
    REQUIRE(dispatched_long_list(host).delta > 0.0f);
    host.tree = table(true, 1000u);
    REQUIRE(cell->get_Row(&value) == S_OK);
    REQUIRE(value == 0);
    REQUIRE(cell->get_Column(&value) == S_OK);
    REQUIRE(value == 0);
    REQUIRE(read_text_property(*cell, UIA_NamePropertyId) == L"row900/size");
    BOOL selected {};
    REQUIRE(cell->get_IsSelected(&selected) == S_OK);
    REQUIRE(selected == TRUE);
    host.tree = table(false, 3u);
    REQUIRE(cell->get_Row(&value) == UIA_E_ELEMENTNOTAVAILABLE);
    cell->Release();
    grid->Release();
    root->Release();
}

TEST_CASE("A grid with one row reveals a clipped column without vertical scrolling", "[win32][uia][grid]")
{
    const auto publish = [](const float scroll) {
        luil::table_config config {};
        config.owner = u8"wide";
        config.columns = { { u8"name", u8"Name", 120.0f }, { u8"path", u8"Path", 160.0f }, { u8"size", u8"Size", 80.0f } };
        config.rows.items = { { u8"key", u8"entry" } };
        config.rows.row_height = 20.0f;
        config.scroll_x = scroll;
        config.frozen_columns = 1;
        config.scroll_horizontal = [](const float delta) { return luil::make_app_action(long_list_intent { u8"horizontal", {}, delta }); };
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::table_element>(std::move(config)), { 0.0f, 0.0f, 480.0f, 360.0f }, 2.0f));
    };
    fake_uia_host host {};
    host.tree = publish(0.0f);
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const grid { root->make_element_provider({ luil::ui_element_kind::virtual_list, u8"wide" }) };
    IRawElementProviderSimple* raw {};
    REQUIRE(grid->GetItem(0, 2, &raw) == S_OK);
    auto* const cell { static_cast<luil::win32::uia_element_provider*>(raw) };
    UiaRect box {};
    REQUIRE(cell->get_BoundingRectangle(&box) == S_OK);
    REQUIRE(box.width == 0.0);
    REQUIRE(cell->Realize() == S_OK);
    const auto& move { dispatched_long_list(host) };
    REQUIRE(move.command == u8"horizontal");
    REQUIRE(move.delta == 120.0f);
    host.tree = publish(move.delta);
    REQUIRE(cell->get_BoundingRectangle(&box) == S_OK);
    REQUIRE(box.width == 160.0);
    cell->Release();
    grid->Release();
    root->Release();
}

TEST_CASE("A long list finds a row it did not build and answers for it from the model", "[win32][uia][virtual]")
{
    fake_uia_host host {};
    host.tree = make_long_list_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const list { root->make_element_provider({ luil::ui_element_kind::virtual_list, u8"files" }) };
    REQUIRE(serves_pattern(*list, UIA_ItemContainerPatternId));

    VARIANT name { text_variant(L"item503") };
    luil::win32::uia_element_provider* const distant { find_item(*list, nullptr, UIA_NamePropertyId, name) };
    static_cast<void>(VariantClear(&name));
    REQUIRE(distant != nullptr);
    REQUIRE(distant->element_id() == luil::virtual_list_row_id(u8"files", u8"item503"));
    REQUIRE(host.tree->find(distant->element_id()) == nullptr);

    // 지어지지 않아도 지어진 행과 같은 것을 답한다.
    REQUIRE(read_text_property(*distant, UIA_NamePropertyId) == L"item503");
    REQUIRE(read_int_property(*distant, UIA_ControlTypePropertyId) == UIA_ListItemControlTypeId);
    REQUIRE(read_int_property(*distant, UIA_PositionInSetPropertyId) == 504);
    REQUIRE(read_int_property(*distant, UIA_SizeOfSetPropertyId) == 1000);
    VARIANT offscreen {};
    REQUIRE(distant->GetPropertyValue(UIA_IsOffscreenPropertyId, &offscreen) == S_OK);
    REQUIRE(offscreen.vt == VT_BOOL);
    REQUIRE(offscreen.boolVal == VARIANT_TRUE);
    UiaRect box { 1.0, 1.0, 1.0, 1.0 };
    REQUIRE(distant->get_BoundingRectangle(&box) == S_OK);
    REQUIRE(box.width == 0.0);
    IRawElementProviderFragment* parent { nullptr };
    REQUIRE(distant->Navigate(NavigateDirection_Parent, &parent) == S_OK);
    REQUIRE(parent != nullptr);
    REQUIRE(static_cast<luil::win32::uia_element_provider*>(parent)->element_id().owner == u8"files");
    parent->Release();
    BOOL selected { TRUE };
    REQUIRE(distant->get_IsSelected(&selected) == S_OK);
    REQUIRE(selected == FALSE);

    // 실행도 모델로 간다.
    REQUIRE(distant->AddToSelection() == S_OK);
    REQUIRE(dispatched_long_list(host).command == u8"add");
    REQUIRE(dispatched_long_list(host).key == u8"item503");
    host.dispatched.clear();

    // 들이기는 그 행을 창 안으로 흘린다.
    REQUIRE(serves_pattern(*distant, UIA_VirtualizedItemPatternId));
    REQUIRE(distant->Realize() == S_OK);
    REQUIRE(dispatched_long_list(host).command == u8"scroll");
    const float delta { dispatched_long_list(host).delta };
    REQUIRE(delta == 504.0f * 20.0f - 200.0f);
    host.dispatched.clear();

    // 앱이 흘려 행이 지어지면 같은 provider가 tree의 행으로 답한다 (id가 같다).
    host.tree = make_long_list_tree(delta);
    REQUIRE(host.tree->find(distant->element_id()) != nullptr);
    REQUIRE(distant->get_BoundingRectangle(&box) == S_OK);
    REQUIRE(box.width > 0.0);
    // 이미 창 안이면 들이기는 할 일이 없다.
    REQUIRE(distant->Realize() == S_OK);
    REQUIRE(host.dispatched.empty());

    distant->Release();
    list->Release();
    root->Release();
}

TEST_CASE("A long list reads every selected row back, not only the built ones", "[win32][uia][virtual]")
{
    fake_uia_host host {};
    host.tree = make_long_list_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const list { root->make_element_provider({ luil::ui_element_kind::virtual_list, u8"files" }) };
    const std::vector<std::u8string> selection { read_selection(*list) };
    REQUIRE(selection.size() == 200u);
    REQUIRE(selection.front() == u8"item0");
    REQUIRE(selection.back() == u8"item995");
    list->Release();
    root->Release();
}

TEST_CASE("Finding items by selection, automation id and order walks the whole model", "[win32][uia][virtual]")
{
    fake_uia_host host {};
    host.tree = make_long_list_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const list { root->make_element_provider({ luil::ui_element_kind::virtual_list, u8"files" }) };

    const VARIANT chosen { bool_variant(true) };
    luil::win32::uia_element_provider* const first { find_item(*list, nullptr, UIA_SelectionItemIsSelectedPropertyId, chosen) };
    REQUIRE(first != nullptr);
    REQUIRE(first->element_id() == luil::virtual_list_row_id(u8"files", u8"item0"));
    luil::win32::uia_element_provider* const second { find_item(*list, first, UIA_SelectionItemIsSelectedPropertyId, chosen) };
    REQUIRE(second != nullptr);
    REQUIRE(second->element_id() == luil::virtual_list_row_id(u8"files", u8"item5"));
    const VARIANT unchosen { bool_variant(false) };
    luil::win32::uia_element_provider* const plain { find_item(*list, first, UIA_SelectionItemIsSelectedPropertyId, unchosen) };
    REQUIRE(plain != nullptr);
    REQUIRE(plain->element_id() == luil::virtual_list_row_id(u8"files", u8"item1"));

    // property 없음은 다음 항목이다. 끝 뒤에는 없다.
    const VARIANT none {};
    luil::win32::uia_element_provider* const next { find_item(*list, plain, 0, none) };
    REQUIRE(next != nullptr);
    REQUIRE(next->element_id() == luil::virtual_list_row_id(u8"files", u8"item2"));

    // AutomationId는 `kind:owner`이고, 행의 owner는 목록 owner와 키 사이에 U+001F가 든 값이다.
    const std::wstring wanted { std::to_wstring(static_cast<std::uint32_t>(luil::ui_element_kind::virtual_list_row)) + L":files\u001Fitem700" };
    VARIANT automation { text_variant(wanted.c_str()) };
    luil::win32::uia_element_provider* const by_id { find_item(*list, nullptr, UIA_AutomationIdPropertyId, automation) };
    static_cast<void>(VariantClear(&automation));
    REQUIRE(by_id != nullptr);
    REQUIRE(by_id->element_id() == luil::virtual_list_row_id(u8"files", u8"item700"));
    REQUIRE(read_text_property(*by_id, UIA_AutomationIdPropertyId) == wanted);

    VARIANT last_name { text_variant(L"item999") };
    luil::win32::uia_element_provider* const last { find_item(*list, nullptr, UIA_NamePropertyId, last_name) };
    static_cast<void>(VariantClear(&last_name));
    REQUIRE(last != nullptr);
    REQUIRE(find_item(*list, last, 0, none) == nullptr);

    // 모델로 답할 수 없는 property는 UIA 규약대로 거절한다.
    VARIANT help { text_variant(L"x") };
    IRawElementProviderSimple* refused { nullptr };
    REQUIRE(list->FindItemByProperty(nullptr, UIA_HelpTextPropertyId, help, &refused) == E_INVALIDARG);
    static_cast<void>(VariantClear(&help));

    for (luil::win32::uia_element_provider* const item : { first, second, plain, next, by_id, last })
        item->Release();
    list->Release();
    root->Release();
}

TEST_CASE("Combo validation has two readable nodes and one notification", "[win32][uia][combo]")
{
    const auto publish = [](const std::u8string& error) {
        luil::combo_box_config config {};
        config.validation_message = error;
        auto combo { std::make_unique<luil::combo_box_element>(luil::ui_element_id { kind_item, u8"author" }, luil::text_input_view {}, std::move(config)) };
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(combo), { 0.0f, 0.0f, 200.0f, 80.0f }, 1.0f));
    };
    fake_uia_host host {};
    host.tree = publish(u8"");
    const auto before { luil::make_access_snapshot(*host.tree) };
    auto* const root { new luil::win32::uia_root_provider { host } };
    recording_event_sink sink {};
    sink.root = static_cast<IRawElementProviderSimple*>(root);
    root->set_event_sink_for_test(sink);
    host.tree = publish(u8"Check author");
    const auto invalid { luil::make_access_snapshot(*host.tree) };
    root->announce_changes(luil::diff_access_snapshots(before, invalid));
    const auto notifications = [&]() {
        return std::count_if(sink.records.begin(), sink.records.end(), [](const auto& item) { return item.kind == u8"notification"; });
    };
    REQUIRE(notifications() == 1);
    for (const auto* const owner : { u8"author", u8"author:input" })
    {
        auto* const provider { root->make_element_provider({ kind_item, owner }) };
        REQUIRE(read_text_property(*provider, UIA_HelpTextPropertyId) == L"Check author");
        VARIANT valid {};
        REQUIRE(provider->GetPropertyValue(UIA_IsDataValidForFormPropertyId, &valid) == S_OK);
        REQUIRE(valid.vt == VT_BOOL);
        REQUIRE(valid.boolVal == VARIANT_FALSE);
        provider->Release();
    }
    sink.records.clear();
    host.tree = publish(u8"");
    root->announce_changes(luil::diff_access_snapshots(invalid, luil::make_access_snapshot(*host.tree)));
    REQUIRE(notifications() == 0);
    root->Release();
}

TEST_CASE("An invalid text field reads its error and announces it once it appears", "[win32][uia][number]")
{
    // 같은 칸을 오류 없이, 오류와 함께 두 번 짓는다 — frame마다 새 tree다.
    const auto make_field_tree = [](const std::u8string_view error) {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        luil::text_input_config config {};
        config.error = std::u8string { error };
        luil::text_input_view view {};
        view.text = u8"9000";
        auto input { std::make_unique<luil::text_input_element>(luil::ui_element_id { kind_item, u8"seconds" }, std::move(view), std::move(config)) };
        input->set_access_name(u8"제한 시간");
        root->add(std::move(input));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    };

    fake_uia_host host {};
    host.tree = make_field_tree(u8"");
    const luil::access_snapshot before { luil::make_access_snapshot(*host.tree) };
    auto* const root { new luil::win32::uia_root_provider { host } };
    recording_event_sink sink {};
    sink.root = static_cast<IRawElementProviderSimple*>(root);
    root->set_event_sink_for_test(sink);

    luil::win32::uia_element_provider* const field { root->make_element_provider({ kind_item, u8"seconds" }) };
    VARIANT valid {};
    REQUIRE(field->GetPropertyValue(UIA_IsDataValidForFormPropertyId, &valid) == S_OK);
    REQUIRE(valid.vt == VT_BOOL);
    REQUIRE(valid.boolVal == VARIANT_TRUE);

    host.tree = make_field_tree(u8"3600 이하로 적어 주세요");
    root->announce_changes(luil::diff_access_snapshots(before, luil::make_access_snapshot(*host.tree)));
    // 상태가 뒤집힌 것, 도움말이 바뀐 것, 그리고 그 글을 읽으라는 알림이다.
    REQUIRE(sink.records.size() == 3u);
    REQUIRE(sink.records[0].property == UIA_IsDataValidForFormPropertyId);
    REQUIRE(sink.records[1].property == UIA_HelpTextPropertyId);
    REQUIRE(sink.records[1].new_text == L"3600 이하로 적어 주세요");
    REQUIRE(sink.records[2].kind == u8"notification");
    REQUIRE(sink.records[2].owner == u8"seconds");
    REQUIRE(sink.records[2].new_text == L"3600 이하로 적어 주세요");

    // 지금 tree에서 읽으면 오류가 도움말·설명이고 이름은 앱이 단 것이다.
    REQUIRE(read_text_property(*field, UIA_NamePropertyId) == L"제한 시간");
    REQUIRE(read_text_property(*field, UIA_HelpTextPropertyId) == L"3600 이하로 적어 주세요");
    REQUIRE(read_text_property(*field, UIA_FullDescriptionPropertyId) == L"3600 이하로 적어 주세요");
    REQUIRE(field->GetPropertyValue(UIA_IsDataValidForFormPropertyId, &valid) == S_OK);
    REQUIRE(valid.boolVal == VARIANT_FALSE);

    // 오류가 사라질 때는 알림 없이 상태와 도움말만 돌아온다.
    sink.records.clear();
    const luil::access_snapshot invalid { luil::make_access_snapshot(*host.tree) };
    host.tree = make_field_tree(u8"");
    root->announce_changes(luil::diff_access_snapshots(invalid, luil::make_access_snapshot(*host.tree)));
    REQUIRE(sink.records.size() == 2u);
    REQUIRE(sink.records[0].property == UIA_IsDataValidForFormPropertyId);
    REQUIRE(sink.records[1].property == UIA_HelpTextPropertyId);

    field->Release();
    root->Release();
}

namespace {
    // 자식 하나가 UIA에 내주는 값들이다: 이름, 컨트롤 형, AutomationId, 화면 자리.
    struct child_facts
    {
        std::u8string owner {};
        std::wstring name {};
        long control_type { 0 };
        std::wstring automation_id {};
        double left { 0.0 };
        double top { 0.0 };
        double width { 0.0 };
        double height { 0.0 };

        [[nodiscard]] bool operator==(const child_facts&) const = default;
    };

    [[nodiscard]] long read_integer_property(luil::win32::uia_element_provider& provider, const PROPERTYID property)
    {
        VARIANT value {};
        REQUIRE(provider.GetPropertyValue(property, &value) == S_OK);
        REQUIRE(value.vt == VT_I4);
        const long result { value.lVal };
        static_cast<void>(VariantClear(&value));
        return result;
    }

    // 표면 root의 자식들을 클라이언트처럼 첫 자식에서 형제로 잇는다.
    [[nodiscard]] std::vector<child_facts> read_children(luil::win32::uia_root_provider& root)
    {
        std::vector<child_facts> facts {};
        IRawElementProviderFragment* step { nullptr };
        REQUIRE(root.Navigate(NavigateDirection_FirstChild, &step) == S_OK);
        while (step != nullptr)
        {
            auto* const child { static_cast<luil::win32::uia_element_provider*>(step) };
            UiaRect rect {};
            REQUIRE(child->get_BoundingRectangle(&rect) == S_OK);
            facts.push_back({
                child->element_id().owner,
                read_text_property(*child, UIA_NamePropertyId),
                read_integer_property(*child, UIA_ControlTypePropertyId),
                read_text_property(*child, UIA_AutomationIdPropertyId),
                rect.left,
                rect.top,
                rect.width,
                rect.height,
            });
            IRawElementProviderFragment* next { nullptr };
            REQUIRE(child->Navigate(NavigateDirection_NextSibling, &next) == S_OK);
            child->Release();
            step = next;
        }
        return facts;
    }
}

TEST_CASE("Drawing a frame with the inspector on leaves the UIA children as they were", "[win32][uia][inspector]")
{
    fake_uia_host host {};
    host.tree = make_page_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    const std::vector<child_facts> before { read_children(*root) };
    REQUIRE(before.size() == 3u);

    // 검사기를 켜고 윤곽, 정보 상자, 팔레트 견본까지 모두 그린다. overlay는 그리기만 하므로 접근 tree에 닿지 않는다.
    luil::inspector_config config {};
    config.enabled = true;
    config.pick = luil::inspector_pick::selected;
    config.selected = { kind_item, u8"volume" };
    config.outline_all = true;
    config.show_palette = true;
    SkBitmap pixels {};
    pixels.allocN32Pixels(400, 300);
    SkCanvas canvas { pixels };
    luil::frame_state state {};
    state.width = 400;
    state.height = 300;
    state.tree = host.tree.get();
    state.inspector = &config;
    luil::draw_frame(canvas, nullptr, nullptr, state);

    const std::vector<child_facts> after { read_children(*root) };
    REQUIRE(after == before);
    root->Release();
}

namespace {
    // 굵게·밑줄 [0, 3)과 기울임 [4, 7)을 그리는 여러 줄 칸이다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_styled_memo_tree(luil::text_input_view value)
    {
        luil::text_span strong { 0, 3, luil::text_color_role::primary, true };
        strong.underline = true;
        luil::text_span leaning { 4, 7 };
        leaning.italic = true;
        luil::text_area_config config {};
        config.spans = std::make_shared<const std::vector<luil::text_span>>(std::vector<luil::text_span> { strong, leaning });
        auto memo { std::make_unique<luil::text_area_element>(luil::ui_element_id { kind_item, u8"memo" }, std::move(value), std::move(config)) };
        const luil::text_measurer measurer { fixed_glyph_width };
        memo->arrange({ .slot = { 0.0f, 0.0f, 200.0f, 100.0f }, .scale = 1.0f, .measurer = &measurer });
        return std::make_shared<const luil::ui_tree>(std::move(memo));
    }

    [[nodiscard]] VARIANT attribute_of(luil::win32::uia_root_provider& root, const std::size_t begin, const std::size_t end, const TEXTATTRIBUTEID attribute)
    {
        auto* const range { new luil::win32::uia_text_range_provider { root, { kind_item, u8"memo" }, begin, end } };
        VARIANT value {};
        REQUIRE(range->GetAttributeValue(attribute, &value) == S_OK);
        range->Release();
        return value;
    }

    [[nodiscard]] bool reserved_mixed(const VARIANT& value)
    {
        IUnknown* mixed { nullptr };
        REQUIRE(UiaGetReservedMixedAttributeValue(&mixed) == S_OK);
        return value.vt == VT_UNKNOWN && value.punkVal == mixed;
    }

    [[nodiscard]] bool reserved_not_supported(const VARIANT& value)
    {
        IUnknown* not_supported { nullptr };
        REQUIRE(UiaGetReservedNotSupportedValue(&not_supported) == S_OK);
        return value.vt == VT_UNKNOWN && value.punkVal == not_supported;
    }

    [[nodiscard]] long long_of(const VARIANT& value)
    {
        REQUIRE(value.vt == VT_I4);
        return value.lVal;
    }

    [[nodiscard]] bool bool_of(const VARIANT& value)
    {
        REQUIRE(value.vt == VT_BOOL);
        return value.boolVal != VARIANT_FALSE;
    }

    // 문서 전체에서 그 값의 범위를 찾는다. 없으면 빈 값이다.
    [[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> found_range(luil::win32::uia_root_provider& root, const std::size_t end, const TEXTATTRIBUTEID attribute, const VARIANT& value, const bool backward)
    {
        auto* const document { new luil::win32::uia_text_range_provider { root, { kind_item, u8"memo" }, 0, end } };
        ITextRangeProvider* found { nullptr };
        REQUIRE(document->FindAttribute(attribute, value, backward ? TRUE : FALSE, &found) == S_OK);
        document->Release();
        if (found == nullptr)
            return std::nullopt;
        const auto* const range { static_cast<luil::win32::uia_text_range_provider*>(found) };
        const std::pair<std::size_t, std::size_t> result { range->begin_offset(), range->end_offset() };
        found->Release();
        return result;
    }
}

TEST_CASE("Text ranges answer the bold, italic and underline of the spans the area draws", "[win32][uia][rich-text]")
{
    fake_uia_host host {};
    host.tree = make_styled_memo_tree({ .text = u8"abc def ghi" });
    host.text_target = static_cast<luil::text_input_target>(7);
    auto* const root { new luil::win32::uia_root_provider { host } };

    REQUIRE(long_of(attribute_of(*root, 0, 3, UIA_FontWeightAttributeId)) == 700);
    REQUIRE(bool_of(attribute_of(*root, 0, 3, UIA_IsItalicAttributeId)) == false);
    REQUIRE(long_of(attribute_of(*root, 0, 3, UIA_UnderlineStyleAttributeId)) == TextDecorationLineStyle_Single);
    REQUIRE(long_of(attribute_of(*root, 4, 7, UIA_FontWeightAttributeId)) == 400);
    REQUIRE(bool_of(attribute_of(*root, 4, 7, UIA_IsItalicAttributeId)));
    REQUIRE(long_of(attribute_of(*root, 4, 7, UIA_UnderlineStyleAttributeId)) == TextDecorationLineStyle_None);
    // 빈 범위는 그 자리 뒤 글자의 값이다. 글 끝이면 앞 글자다.
    REQUIRE(long_of(attribute_of(*root, 1, 1, UIA_FontWeightAttributeId)) == 700);
    REQUIRE(long_of(attribute_of(*root, 11, 11, UIA_FontWeightAttributeId)) == 400);

    // 범위 안에서 값이 갈리면 섞였다는 예약 값이다.
    REQUIRE(reserved_mixed(attribute_of(*root, 0, 7, UIA_FontWeightAttributeId)));
    REQUIRE(reserved_mixed(attribute_of(*root, 2, 5, UIA_IsItalicAttributeId)));
    REQUIRE(reserved_mixed(attribute_of(*root, 0, 11, UIA_UnderlineStyleAttributeId)));
    // 다른 속성은 지금처럼 지원하지 않는다는 예약 값이다.
    REQUIRE(reserved_not_supported(attribute_of(*root, 0, 3, UIA_FontNameAttributeId)));
    root->Release();
}

TEST_CASE("Finding an attribute walks to the next or the previous range with that value", "[win32][uia][rich-text]")
{
    fake_uia_host host {};
    host.tree = make_styled_memo_tree({ .text = u8"abc def ghi" });
    host.text_target = static_cast<luil::text_input_target>(7);
    auto* const root { new luil::win32::uia_root_provider { host } };

    VARIANT italic {};
    italic.vt = VT_BOOL;
    italic.boolVal = VARIANT_TRUE;
    REQUIRE(found_range(*root, 11, UIA_IsItalicAttributeId, italic, false) == std::pair<std::size_t, std::size_t> { 4u, 7u });
    VARIANT bold {};
    bold.vt = VT_I4;
    bold.lVal = 700;
    REQUIRE(found_range(*root, 11, UIA_FontWeightAttributeId, bold, true) == std::pair<std::size_t, std::size_t> { 0u, 3u });
    // 보통 굵기는 굵은 낱말 뒤의 나머지 전부다.
    VARIANT normal {};
    normal.vt = VT_I4;
    normal.lVal = 400;
    REQUIRE(found_range(*root, 11, UIA_FontWeightAttributeId, normal, false) == std::pair<std::size_t, std::size_t> { 3u, 11u });
    VARIANT none {};
    none.vt = VT_I4;
    none.lVal = TextDecorationLineStyle_None;
    REQUIRE(found_range(*root, 11, UIA_UnderlineStyleAttributeId, none, true) == std::pair<std::size_t, std::size_t> { 3u, 11u });
    // 찾는 범위 안에 그 값이 없거나, 답하지 않는 값이면 찾지 못한다.
    REQUIRE(found_range(*root, 3, UIA_IsItalicAttributeId, italic, false).has_value() == false);
    VARIANT medium {};
    medium.vt = VT_I4;
    medium.lVal = 500;
    REQUIRE(found_range(*root, 11, UIA_FontWeightAttributeId, medium, false).has_value() == false);
    REQUIRE(found_range(*root, 11, UIA_FontNameAttributeId, italic, false).has_value() == false);
    root->Release();
}

TEST_CASE("While composing, a text range does not answer the format attributes", "[win32][uia][rich-text]")
{
    // 조합 중의 Text 패턴은 조합 글 문서이고 구간은 확정 글 기준이라 서식을 답하지 않는다.
    luil::text_input_view value { .text = u8"abc def ghi", .caret = 11, .anchor = 11 };
    value.composing = true;
    value.composition_text = u8"abc def ghi가";
    value.composition_caret = 14;
    value.composing_begin = 11;
    value.composing_end = 14;
    fake_uia_host host {};
    host.tree = make_styled_memo_tree(std::move(value));
    host.text_target = static_cast<luil::text_input_target>(7);
    auto* const root { new luil::win32::uia_root_provider { host } };
    REQUIRE(reserved_not_supported(attribute_of(*root, 0, 3, UIA_FontWeightAttributeId)));
    VARIANT bold {};
    bold.vt = VT_I4;
    bold.lVal = 700;
    REQUIRE(found_range(*root, 14, UIA_FontWeightAttributeId, bold, false).has_value() == false);
    root->Release();
}

namespace {
    // 막대가 낸 상태를 실은 메시지다 (`menu_bar_config::set_state`).
    struct menu_bar_probe_intent
    {
        luil::menu_bar_state state {};
    };

    [[nodiscard]] std::optional<luil::menu_bar_state> menu_bar_state_of(const luil::input_action& action)
    {
        const auto* const message { std::get_if<luil::app_message>(&action) };
        const auto* const intent { message != nullptr ? message->get<menu_bar_probe_intent>() : nullptr };
        return intent != nullptr ? std::optional<luil::menu_bar_state> { intent->state } : std::nullopt;
    }
}

TEST_CASE("A menu bar is a UIA MenuBar whose items expand and collapse and carry an access key", "[win32][uia][menu-bar]")
{
    for (const bool open : { false, true })
    {
        CAPTURE(open);
        fake_uia_host host {};
        auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        luil::menu_bar_config config {};
        config.owner = u8"main";
        config.items = { { .key = u8"file", .label = u8"파일", .access_key = U'f' }, { .key = u8"edit", .label = u8"Edit", .access_key = U'E' } };
        config.state = open ? luil::menu_bar_state { u8"file", true, false } : luil::menu_bar_state {};
        config.set_state = [](const luil::menu_bar_state& state) { return luil::make_app_action(menu_bar_probe_intent { state }); };
        page->add(std::make_unique<luil::menu_bar_element>(std::move(config)));
        host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 300.0f, 28.0f }, 1.0f));
        auto* const root { new luil::win32::uia_root_provider { host } };
        luil::win32::uia_element_provider* const bar { root->make_element_provider({ luil::ui_element_kind::menu_bar, u8"main" }) };
        luil::win32::uia_element_provider* const file { root->make_element_provider({ luil::ui_element_kind::menu_bar_item, u8"file" }) };

        VARIANT value {};
        REQUIRE(bar->GetPropertyValue(UIA_ControlTypePropertyId, &value) == S_OK);
        REQUIRE(value.vt == VT_I4);
        REQUIRE(value.lVal == UIA_MenuBarControlTypeId);
        REQUIRE(bar->GetPropertyValue(UIA_NamePropertyId, &value) == S_OK);
        REQUIRE(value.vt == VT_BSTR);
        REQUIRE(std::wstring_view { value.bstrVal } == L"메뉴 막대");
        static_cast<void>(VariantClear(&value));

        REQUIRE(file->GetPropertyValue(UIA_ControlTypePropertyId, &value) == S_OK);
        REQUIRE(value.lVal == UIA_MenuItemControlTypeId);
        // 이름은 라벨 그대로다. 덧붙여 그린 "(F)"는 이름에 없고 키는 AccessKey가 읽힌다.
        REQUIRE(file->GetPropertyValue(UIA_NamePropertyId, &value) == S_OK);
        REQUIRE(std::wstring_view { value.bstrVal } == L"파일");
        static_cast<void>(VariantClear(&value));
        REQUIRE(file->GetPropertyValue(UIA_AccessKeyPropertyId, &value) == S_OK);
        REQUIRE(value.vt == VT_BSTR);
        REQUIRE(std::wstring_view { value.bstrVal } == L"Alt+F");
        static_cast<void>(VariantClear(&value));

        // 항목은 Invoke 없이 ExpandCollapse만 내건다 (`expanded`가 있다).
        IUnknown* pattern { nullptr };
        REQUIRE(file->GetPatternProvider(UIA_InvokePatternId, &pattern) == S_OK);
        REQUIRE(pattern == nullptr);
        REQUIRE(file->GetPatternProvider(UIA_ExpandCollapsePatternId, &pattern) == S_OK);
        REQUIRE(pattern != nullptr);
        pattern->Release();
        ExpandCollapseState state { ExpandCollapseState_Collapsed };
        REQUIRE(file->get_ExpandCollapseState(&state) == S_OK);
        REQUIRE(state == (open ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed));

        // 펼치기는 포인터로 연 상태, 접기는 쉬는 막대다. 이미 그 상태면 할 일이 없다.
        REQUIRE(file->Expand() == S_OK);
        REQUIRE(host.dispatched.size() == (open ? 0u : 1u));
        if (open == false)
            REQUIRE(menu_bar_state_of(host.dispatched.front()) == luil::menu_bar_state { u8"file", true, false });
        host.dispatched.clear();
        REQUIRE(file->Collapse() == S_OK);
        REQUIRE(host.dispatched.size() == (open ? 1u : 0u));
        if (open)
            REQUIRE(menu_bar_state_of(host.dispatched.front()) == luil::menu_bar_state {});

        file->Release();
        bar->Release();
        root->Release();
    }
}

namespace {
    struct probe_day_intent
    {
        std::chrono::year_month_day day {};
    };

    [[nodiscard]] std::chrono::year_month_day probe_date(const unsigned day)
    {
        return { std::chrono::year { 2026 }, std::chrono::November, std::chrono::day { day } };
    }

    // 3일을 고른 2026년 11월 달력과 닫힌 날짜 칸을 담은 화면이다. 커서는 3일이다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_date_tree()
    {
        auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        luil::calendar_config calendar {};
        calendar.owner = u8"trip";
        calendar.value = probe_date(3);
        calendar.cursor = probe_date(3);
        calendar.select = [](const std::chrono::year_month_day day) { return luil::make_app_action(probe_day_intent { day }); };
        page->add(std::make_unique<luil::calendar_element>(std::move(calendar)));
        luil::date_field_config field {};
        field.owner = u8"due";
        field.value = probe_date(3);
        field.set_open = [](const bool state) { return luil::make_app_action(probe_state_intent { state }); };
        page->add(std::make_unique<luil::date_field_element>(std::move(field)));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 300.0f, 400.0f }, 1.0f));
    }
}

TEST_CASE("The date field expands by a target state message and reads its shown date", "[win32][uia][date-picker]")
{
    fake_uia_host host {};
    host.tree = make_date_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const field { root->make_element_provider({ luil::ui_element_kind::date_field, u8"due" }) };

    ExpandCollapseState state { ExpandCollapseState_Expanded };
    REQUIRE(field->get_ExpandCollapseState(&state) == S_OK);
    REQUIRE(state == ExpandCollapseState_Collapsed);
    REQUIRE(field->Expand() == S_OK);
    REQUIRE(host.dispatched.size() == 1u);
    const auto* const message { std::get_if<luil::app_message>(&host.dispatched.front()) };
    REQUIRE(message != nullptr);
    REQUIRE(message->get<probe_state_intent>() != nullptr);
    REQUIRE(message->get<probe_state_intent>()->state == true);
    REQUIRE(read_text_property(*field, UIA_NamePropertyId) == L"날짜");
    IUnknown* pattern { nullptr };
    REQUIRE(field->GetPatternProvider(UIA_ValuePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    IValueProvider* text { nullptr };
    REQUIRE(pattern->QueryInterface(__uuidof(IValueProvider), reinterpret_cast<void**>(&text)) == S_OK);
    BSTR spoken { nullptr };
    REQUIRE(text->get_Value(&spoken) == S_OK);
    REQUIRE(std::wstring { spoken, SysStringLen(spoken) } == L"2026년 11월 3일");
    SysFreeString(spoken);
    text->Release();
    pattern->Release();

    field->Release();
    root->Release();
}

TEST_CASE("The calendar grid serves the chosen day as its selection and a day selects through its click", "[win32][uia][date-picker]")
{
    fake_uia_host host {};
    host.tree = make_date_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    luil::win32::uia_element_provider* const grid { root->make_element_provider({ luil::ui_element_kind::calendar_grid, u8"trip" }) };

    // 격자는 Selection 패턴이고 선택은 고른 날 하나다.
    IUnknown* pattern { nullptr };
    REQUIRE(grid->GetPatternProvider(UIA_SelectionPatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    pattern->Release();
    REQUIRE(read_text_property(*grid, UIA_NamePropertyId) == L"2026년 11월");
    SAFEARRAY* array { nullptr };
    REQUIRE(grid->GetSelection(&array) == S_OK);
    REQUIRE(array != nullptr);
    LONG lower { 0 };
    LONG upper { -1 };
    REQUIRE(SafeArrayGetLBound(array, 1, &lower) == S_OK);
    REQUIRE(SafeArrayGetUBound(array, 1, &upper) == S_OK);
    REQUIRE(upper - lower + 1 == 1);
    IUnknown* item { nullptr };
    REQUIRE(SafeArrayGetElement(array, &lower, &item) == S_OK);
    REQUIRE(item != nullptr);
    REQUIRE(static_cast<luil::win32::uia_element_provider*>(static_cast<IRawElementProviderSimple*>(item))->element_id() == luil::calendar_element::day_id(u8"trip", probe_date(3)));
    item->Release();
    static_cast<void>(SafeArrayDestroy(array));

    // 고른 날을 다시 고르면 할 일이 없고, 다른 날의 Select는 그 날의 `select`다 (`move_to`가 없어 커서 메시지는 없다).
    luil::win32::uia_element_provider* const chosen { root->make_element_provider(luil::calendar_element::day_id(u8"trip", probe_date(3))) };
    REQUIRE(chosen->Select() == S_OK);
    REQUIRE(host.dispatched.empty());
    luil::win32::uia_element_provider* const other { root->make_element_provider(luil::calendar_element::day_id(u8"trip", probe_date(12))) };
    REQUIRE(read_text_property(*other, UIA_NamePropertyId) == L"2026년 11월 12일 목요일");
    REQUIRE(other->Select() == S_OK);
    REQUIRE(host.dispatched.size() == 1u);
    const auto* const message { std::get_if<luil::app_message>(&host.dispatched.front()) };
    REQUIRE(message != nullptr);
    REQUIRE(message->get<probe_day_intent>() != nullptr);
    REQUIRE(message->get<probe_day_intent>()->day == probe_date(12));

    other->Release();
    chosen->Release();
    grid->Release();
    root->Release();
}

namespace {
    // 덮개 풍선과 비modal 풍선의 화면이다. 닫기는 `dismiss(close_button)`을 tag로 나른다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_tip_tree(const bool modal)
    {
        auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        luil::teaching_tip_config config {};
        config.owner = u8"tip";
        config.title = u8"새 기능";
        config.modal = modal;
        config.primary = luil::teaching_tip_button { u8"써 보기", tagged_action(u8"try") };
        config.dismiss = [](const luil::teaching_tip_dismiss_reason reason) {
            return luil::make_app_action(probe_intent { reason == luil::teaching_tip_dismiss_reason::close_button ? u8"close-button" : u8"other" });
        };
        page->add(std::make_unique<luil::teaching_tip_element>(std::move(config)));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f));
    }
}

TEST_CASE("A teaching tip is a UIA Window when modal and a Pane when not, and its close button carries the close reason", "[win32][uia][teaching-tip]")
{
    for (const bool modal : { true, false })
    {
        CAPTURE(modal);
        fake_uia_host host {};
        host.tree = make_tip_tree(modal);
        auto* const root { new luil::win32::uia_root_provider { host } };
        luil::win32::uia_element_provider* const tip { root->make_element_provider({ luil::ui_element_kind::teaching_tip, u8"tip" }) };
        luil::win32::uia_element_provider* const close { root->make_element_provider(luil::teaching_tip_element::close_id(u8"tip")) };
        luil::win32::uia_element_provider* const primary { root->make_element_provider(luil::teaching_tip_element::primary_id(u8"tip")) };

        REQUIRE(read_int_property(*tip, UIA_ControlTypePropertyId) == (modal ? UIA_WindowControlTypeId : UIA_PaneControlTypeId));
        REQUIRE(read_text_property(*tip, UIA_NamePropertyId) == L"새 기능");
        REQUIRE(read_int_property(*close, UIA_ControlTypePropertyId) == UIA_ButtonControlTypeId);
        REQUIRE(read_text_property(*close, UIA_NamePropertyId) == L"닫기");
        REQUIRE(close->Invoke() == S_OK);
        REQUIRE(dispatched_tag(host) == u8"close-button");
        host.dispatched.clear();
        REQUIRE(read_text_property(*primary, UIA_NamePropertyId) == L"써 보기");
        REQUIRE(primary->Invoke() == S_OK);
        REQUIRE(dispatched_tag(host) == u8"try");

        primary->Release();
        close->Release();
        tip->Release();
        root->Release();
    }
}

TEST_CASE("A modal dialog says so through IsDialog and the Window pattern, and a non-modal one does not", "[win32][uia][teaching-tip]")
{
    for (const bool modal : { true, false })
    {
        CAPTURE(modal);
        fake_uia_host host {};
        host.tree = make_tip_tree(modal);
        auto* const root { new luil::win32::uia_root_provider { host } };
        luil::win32::uia_element_provider* const tip { root->make_element_provider({ luil::ui_element_kind::teaching_tip, u8"tip" }) };
        luil::win32::uia_element_provider* const primary { root->make_element_provider(luil::teaching_tip_element::primary_id(u8"tip")) };

        VARIANT dialog {};
        REQUIRE(tip->GetPropertyValue(UIA_IsDialogPropertyId, &dialog) == S_OK);
        REQUIRE((dialog.vt == VT_BOOL && dialog.boolVal == VARIANT_TRUE) == modal);
        IUnknown* pattern { nullptr };
        REQUIRE(tip->GetPatternProvider(UIA_WindowPatternId, &pattern) == S_OK);
        REQUIRE((pattern != nullptr) == modal);
        if (pattern != nullptr)
        {
            IWindowProvider* window { nullptr };
            REQUIRE(pattern->QueryInterface(__uuidof(IWindowProvider), reinterpret_cast<void**>(&window)) == S_OK);
            BOOL answer { FALSE };
            REQUIRE(window->get_IsModal(&answer) == S_OK);
            REQUIRE(answer == TRUE);
            REQUIRE(window->get_CanMaximize(&answer) == S_OK);
            REQUIRE(answer == FALSE);
            REQUIRE(window->Close() == UIA_E_INVALIDOPERATION);
            window->Release();
            pattern->Release();
        }

        // 대화상자 안의 단추는 대화상자가 아니다.
        VARIANT inner {};
        REQUIRE(primary->GetPropertyValue(UIA_IsDialogPropertyId, &inner) == S_OK);
        REQUIRE(inner.vt == VT_EMPTY);
        IUnknown* inner_pattern { nullptr };
        REQUIRE(primary->GetPatternProvider(UIA_WindowPatternId, &inner_pattern) == S_OK);
        REQUIRE(inner_pattern == nullptr);

        primary->Release();
        tip->Release();
        root->Release();
    }
}

TEST_CASE("A child window whose element sits behind a modal is taken out of the UIA tree", "[win32][uia][webview]")
{
    // 아래층 웹뷰는 modal의 덮개 밑에서도 창이 남는다. 대신 세울 것을 주지 않으면 UIA가 그 창을 root의 자식으로 세운다.
    const HWND window { CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr) };
    REQUIRE(window != nullptr);
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    page->add(std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"confirm" }, luil::text_button_config { .text = u8"확인" }));
    luil::teaching_tip_config config {};
    config.owner = u8"tip";
    config.title = u8"새 기능";
    config.modal = true;
    page->add(std::make_unique<luil::teaching_tip_element>(std::move(config)));
    fake_uia_host host {};
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f));
    host.embedding = { kind_item, u8"confirm" };
    host.embedded_window = window;
    REQUIRE_FALSE(host.tree->access_contains(host.embedding));
    auto* const root { new luil::win32::uia_root_provider { host } };

    IRawElementProviderSimple* overridden { nullptr };
    REQUIRE(root->GetOverrideProviderForHwnd(window, &overridden) == S_OK);
    REQUIRE(overridden != nullptr);
    ProviderOptions options {};
    REQUIRE(overridden->get_ProviderOptions(&options) == S_OK);
    REQUIRE((options & ProviderOptions_OverrideProvider) != 0);
    for (const PROPERTYID property : { UIA_IsControlElementPropertyId, UIA_IsContentElementPropertyId })
    {
        VARIANT value {};
        REQUIRE(overridden->GetPropertyValue(property, &value) == S_OK);
        REQUIRE((value.vt == VT_BOOL && value.boolVal == VARIANT_FALSE));
    }
    IRawElementProviderFragment* fragment { nullptr };
    REQUIRE(overridden->QueryInterface(__uuidof(IRawElementProviderFragment), reinterpret_cast<void**>(&fragment)) == S_OK);
    IRawElementProviderFragment* next { nullptr };
    for (const NavigateDirection direction : { NavigateDirection_FirstChild, NavigateDirection_NextSibling, NavigateDirection_PreviousSibling })
    {
        REQUIRE(fragment->Navigate(direction, &next) == S_OK);
        REQUIRE(next == nullptr);
    }
    REQUIRE(fragment->Navigate(NavigateDirection_Parent, &next) == S_OK);
    REQUIRE(next == static_cast<IRawElementProviderFragment*>(root));
    next->Release();
    fragment->Release();
    overridden->Release();

    // 모르는 창과 tree에 없는 요소의 창은 지금처럼 기본 provider대로 선다.
    REQUIRE(root->GetOverrideProviderForHwnd(GetDesktopWindow(), &overridden) == S_OK);
    REQUIRE(overridden == nullptr);
    host.embedding = { kind_item, u8"gone" };
    REQUIRE(root->GetOverrideProviderForHwnd(window, &overridden) == S_OK);
    REQUIRE(overridden == nullptr);

    root->Release();
    DestroyWindow(window);
}

TEST_CASE("UIA children of a tree in a page transition are the new screen's alone", "[win32][uia][page-transition]")
{
    // 떠나는 화면은 따로 지은 tree라 어느 frame의 접근 tree에도 없다. 전환 요소와 덮개는 구조라 접힌다.
    auto prior_root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"prior" }) };
    prior_root->add(std::make_unique<role_probe>(luil::ui_element_id { kind_item, u8"old" }, luil::access_role::button));
    const auto prior { std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(prior_root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f)) };
    auto screen { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"next" }) };
    screen->add(std::make_unique<role_probe>(luil::ui_element_id { kind_item, u8"new" }, luil::access_role::button));
    const luil::page_transition transition { prior, std::chrono::steady_clock::now(), {} };
    auto element { std::make_unique<luil::page_transition_element>(luil::page_transition_config { u8"page", transition }, std::move(screen)) };

    fake_uia_host host {};
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(element), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    REQUIRE(host.tree->find({ luil::ui_element_kind::page_transition_cover, u8"page" }) != nullptr);
    auto* const root { new luil::win32::uia_root_provider { host } };

    IRawElementProviderFragment* first { nullptr };
    REQUIRE(root->Navigate(NavigateDirection_FirstChild, &first) == S_OK);
    REQUIRE(first != nullptr);
    auto* const only { static_cast<luil::win32::uia_element_provider*>(first) };
    REQUIRE(only->element_id() == luil::ui_element_id { kind_item, u8"new" });
    IRawElementProviderFragment* next { nullptr };
    REQUIRE(only->Navigate(NavigateDirection_NextSibling, &next) == S_OK);
    REQUIRE(next == nullptr);
    IRawElementProviderFragment* last { nullptr };
    REQUIRE(root->Navigate(NavigateDirection_LastChild, &last) == S_OK);
    REQUIRE(last != nullptr);
    REQUIRE(static_cast<luil::win32::uia_element_provider*>(last)->element_id() == luil::ui_element_id { kind_item, u8"new" });

    last->Release();
    only->Release();
    root->Release();
}

TEST_CASE("A disabled button announces when it becomes enabled and a live region announces its text", "[win32][uia][live]")
{
    const auto make_tree = [](const bool enabled, const std::u8string_view status) {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"send" }, luil::text_button_config { .text = u8"보내기" }) };
        button->set_enabled(enabled);
        button->set_tooltip(enabled ? u8"" : u8"받는 사람이 없습니다");
        root->add(std::move(button));
        auto note { std::make_unique<luil::label_element>(luil::ui_element_id { kind_item, u8"status" }, luil::label_config { .text = std::u8string { status } }) };
        note->set_live_region(luil::access_live::polite);
        root->add(std::move(note));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    };

    fake_uia_host host {};
    host.tree = make_tree(false, u8"대기");
    const luil::access_snapshot before { luil::make_access_snapshot(*host.tree) };
    auto* const root { new luil::win32::uia_root_provider { host } };
    recording_event_sink sink {};
    sink.root = static_cast<IRawElementProviderSimple*>(root);
    root->set_event_sink_for_test(sink);

    // 지금 tree에서 읽으면 비활성 까닭이 도움말이고 상태 글은 polite live region이다.
    auto* const status { root->make_element_provider({ kind_item, u8"status" }) };
    VARIANT live {};
    REQUIRE(status->GetPropertyValue(UIA_LiveSettingPropertyId, &live) == S_OK);
    REQUIRE(live.vt == VT_I4);
    REQUIRE(live.lVal == Polite);
    status->Release();

    host.tree = make_tree(true, u8"보내는 중");
    root->announce_changes(luil::diff_access_snapshots(before, luil::make_access_snapshot(*host.tree)));
    // 단추의 도움말과 활성, 상태 글의 이름, 그리고 그 글을 읽으라는 live region 알림이다.
    REQUIRE(sink.records.size() == 4u);
    REQUIRE(sink.records[0].owner == u8"send");
    REQUIRE(sink.records[0].property == UIA_HelpTextPropertyId);
    REQUIRE(sink.records[0].old_text == L"받는 사람이 없습니다");
    REQUIRE(sink.records[1].owner == u8"send");
    REQUIRE(sink.records[1].property == UIA_IsEnabledPropertyId);
    REQUIRE(sink.records[2].owner == u8"status");
    REQUIRE(sink.records[2].property == UIA_NamePropertyId);
    REQUIRE(sink.records[3].kind == u8"live");
    REQUIRE(sink.records[3].owner == u8"status");

    root->Release();
}

TEST_CASE("Invoke through UI Automation asks for the policy click hook", "[win32][uia][invoke]")
{
    fake_uia_host host {};
    auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"save" }, luil::text_button_config { .text = u8"저장" }) };
    button->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return { luil::input_action { luil::ui_command::window_minimize } }; });
    button->set_tab_stop(false);
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(button), { 0.0f, 0.0f, 80.0f, 30.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const provider { root->make_element_provider({ kind_item, u8"save" }) };

    // 액션은 훅과 한 이벤트로 간다 — 마우스처럼 훅 다음에 나가고, 따로 배분하지 않는다.
    REQUIRE(provider->Invoke() == S_OK);
    REQUIRE(host.dispatched.size() == 1u);
    REQUIRE(host.clicked_action_count == 1u);
    REQUIRE(host.clicked == std::vector<luil::ui_element_id> { luil::ui_element_id { kind_item, u8"save" } });

    provider->Release();
    root->Release();
}

TEST_CASE("ScrollIntoView reveals an item in a surface that scrolls its whole content", "[win32][uia][scroll]")
{
    fake_uia_host host {};
    auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"far" }, luil::text_button_config { .text = u8"먼 항목" }) };
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(button), { 0.0f, 0.0f, 80.0f, 30.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const provider { root->make_element_provider({ kind_item, u8"far" }) };

    // 흘리는 창도 흘리는 표면도 없으면 들일 자리가 없다.
    IUnknown* pattern { nullptr };
    REQUIRE(provider->GetPatternProvider(UIA_ScrollItemPatternId, &pattern) == S_OK);
    REQUIRE(pattern == nullptr);
    REQUIRE(provider->ScrollIntoView() == UIA_E_INVALIDOPERATION);

    // 표면이 흘리면 표면이 보인다 (작업 영역보다 긴 popup).
    host.content_scrollable = true;
    REQUIRE(provider->GetPatternProvider(UIA_ScrollItemPatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    pattern->Release();
    REQUIRE(provider->ScrollIntoView() == S_OK);
    REQUIRE(host.revealed.size() == 1u);
    REQUIRE(host.revealed[0].x == 0.0f);
    REQUIRE(host.revealed[0].y == 0.0f);
    REQUIRE(host.revealed[0].width == 80.0f);
    REQUIRE(host.revealed[0].height == 30.0f);

    provider->Release();
    root->Release();
}

TEST_CASE("A scroll area serves the Scroll pattern in percent with 100 as the end", "[win32][uia][scroll]")
{
    std::vector<float> requested {};
    luil::scroll_area_config config {};
    config.owner = u8"log";
    config.content_height = 400.0f;
    config.scroll_offset = 0.0f;
    config.scroll = [](const float) { return luil::input_action {}; };
    config.scroll_to_percent = [&requested](const float percent) {
        requested.push_back(percent);
        return luil::input_action { luil::ui_command::window_minimize };
    };
    fake_uia_host host {};
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::scroll_area_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const provider { root->make_element_provider({ luil::ui_element_kind::scroll_area, u8"log" }) };

    IUnknown* pattern { nullptr };
    REQUIRE(provider->GetPatternProvider(UIA_ScrollPatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    pattern->Release();

    double percent { -2.0 };
    REQUIRE(provider->get_VerticalScrollPercent(&percent) == S_OK);
    REQUIRE(percent == 0.0);
    REQUIRE(provider->get_HorizontalScrollPercent(&percent) == S_OK);
    REQUIRE(percent == UIA_ScrollPatternNoScroll);
    BOOL scrollable { FALSE };
    REQUIRE(provider->get_VerticallyScrollable(&scrollable) == S_OK);
    REQUIRE(scrollable == TRUE);

    // 끝까지는 100이다. 가로는 그대로 두라는 값만 받는다.
    REQUIRE(provider->SetScrollPercent(UIA_ScrollPatternNoScroll, 100.0) == S_OK);
    REQUIRE(requested == std::vector<float> { 100.0f });
    REQUIRE(provider->SetScrollPercent(50.0, UIA_ScrollPatternNoScroll) == UIA_E_INVALIDOPERATION);
    REQUIRE(provider->SetScrollPercent(UIA_ScrollPatternNoScroll, 120.0) == E_INVALIDARG);

    provider->Release();
    root->Release();
}

TEST_CASE("A menu with a height limit serves the Scroll pattern in percent", "[win32][uia][scroll][menu-scroll]")
{
    std::vector<float> requested {};
    luil::menu_config config {};
    config.owner = u8"recent";
    for (int index = 0; index < 40; ++index)
        config.items.push_back({ .key = u8"item" + std::u8string(1, static_cast<char8_t>(u8'a' + index % 26)) + std::u8string(1, static_cast<char8_t>(u8'0' + index / 26)), .label = u8"항목" });
    config.maximum_height = 120.0f;
    config.scroll_offset = luil::menu_element::maximum_scroll_for(config);
    config.scroll = [](const float) { return luil::input_action {}; };
    config.scroll_to_percent = [&requested](const float percent) {
        requested.push_back(percent);
        return luil::input_action { luil::ui_command::window_minimize };
    };
    const float height { luil::menu_element::height_for(config) };
    fake_uia_host host {};
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::menu_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, height }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const provider { root->make_element_provider({ luil::ui_element_kind::menu, u8"recent" }) };

    // 메뉴는 메뉴로 읽히면서 흘리는 창이기도 하다. 끝까지 흘려 둔 자리라 100이다.
    VARIANT type {};
    REQUIRE(provider->GetPropertyValue(UIA_ControlTypePropertyId, &type) == S_OK);
    REQUIRE(type.lVal == UIA_MenuControlTypeId);
    IUnknown* pattern { nullptr };
    REQUIRE(provider->GetPatternProvider(UIA_ScrollPatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    pattern->Release();
    double percent { -2.0 };
    REQUIRE(provider->get_VerticalScrollPercent(&percent) == S_OK);
    REQUIRE(percent == 100.0);
    BOOL scrollable { FALSE };
    REQUIRE(provider->get_VerticallyScrollable(&scrollable) == S_OK);
    REQUIRE(scrollable == TRUE);

    REQUIRE(provider->SetScrollPercent(UIA_ScrollPatternNoScroll, 0.0) == S_OK);
    REQUIRE(requested == std::vector<float> { 0.0f });

    provider->Release();
    root->Release();
}

TEST_CASE("An icon toggle exposes Toggle instead of Invoke and rows open their context menu", "[win32][uia][context-menu]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    luil::button_config bold_config {};
    bold_config.glyph = 0xEA60;
    bold_config.toggle = true;
    bold_config.active = true;
    auto bold { std::make_unique<luil::button_element>(luil::ui_element_id { kind_item, u8"bold" }, std::move(bold_config)) };
    bold->set_tooltip(u8"굵게");
    bold->set_action(luil::ui_trigger::left_click, tagged_action(u8"bold"));
    page->add(std::move(bold));
    auto row { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"row" }, luil::text_button_config { .text = u8"행" }) };
    row->set_action(luil::ui_trigger::left_click, tagged_action(u8"open"));
    row->set_action(luil::ui_trigger::right_click, tagged_action(u8"menu"));
    page->add(std::move(row));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    // 켜고 끄는 아이콘 단추는 Toggle이고 켜짐이다. 상태를 든 단추라 Invoke는 내걸지 않는다.
    luil::win32::uia_element_provider* const toggle { root->make_element_provider({ kind_item, u8"bold" }) };
    IUnknown* pattern { nullptr };
    REQUIRE(toggle->GetPatternProvider(UIA_TogglePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    pattern->Release();
    IUnknown* none { nullptr };
    REQUIRE(toggle->GetPatternProvider(UIA_InvokePatternId, &none) == S_OK);
    REQUIRE(none == nullptr);
    ToggleState state { ToggleState_Off };
    REQUIRE(toggle->get_ToggleState(&state) == S_OK);
    REQUIRE(state == ToggleState_On);
    REQUIRE(toggle->Toggle() == S_OK);
    REQUIRE(dispatched_tag(host) == u8"bold");
    host.dispatched.clear();

    // ShowContextMenu는 요소의 오른쪽 클릭이다 (Shift+F10과 같은 액션).
    IRawElementProviderSimple2* simple2 { nullptr };
    luil::win32::uia_element_provider* const opener { root->make_element_provider({ kind_item, u8"row" }) };
    REQUIRE(opener->QueryInterface(__uuidof(IRawElementProviderSimple2), reinterpret_cast<void**>(&simple2)) == S_OK);
    REQUIRE(simple2->ShowContextMenu() == S_OK);
    REQUIRE(dispatched_tag(host) == u8"menu");
    simple2->Release();
    host.dispatched.clear();
    // 오른쪽 클릭이 없는 요소에서는 할 수 없는 일이다.
    REQUIRE(toggle->ShowContextMenu() == static_cast<HRESULT>(UIA_E_INVALIDOPERATION));
    REQUIRE(host.dispatched.empty());

    opener->Release();
    toggle->Release();
    root->Release();
}

TEST_CASE("A disabled choice reads as disabled and refuses Select", "[win32][uia][choice-enabled]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    page->add(std::make_unique<luil::choice_group_element>(luil::choice_group_config {
        .owner = u8"coffee",
        .items = { { u8"latte", u8"라떼" }, { u8"mocha", u8"모카", false } },
        .selected = u8"latte",
        .select = [](const std::u8string& value) { return luil::make_app_action(probe_intent { value }); },
    }));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    luil::win32::uia_element_provider* const mocha { root->make_element_provider({ luil::ui_element_kind::choice, u8"mocha" }) };
    VARIANT enabled {};
    REQUIRE(mocha->GetPropertyValue(UIA_IsEnabledPropertyId, &enabled) == S_OK);
    REQUIRE(enabled.vt == VT_BOOL);
    REQUIRE(enabled.boolVal == VARIANT_FALSE);
    REQUIRE(mocha->Select() == static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED));
    REQUIRE(host.dispatched.empty());

    luil::win32::uia_element_provider* const latte { root->make_element_provider({ luil::ui_element_kind::choice, u8"latte" }) };
    REQUIRE(latte->GetPropertyValue(UIA_IsEnabledPropertyId, &enabled) == S_OK);
    REQUIRE(enabled.boolVal == VARIANT_TRUE);

    latte->Release();
    mocha->Release();
    root->Release();
}

TEST_CASE("A container with a structural role reads as a named pane above its children and explicit names win", "[win32][uia][access-role]")
{
    fake_uia_host host {};
    auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
    auto area { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"nav" }) };
    area->set_access_role(luil::access_role::pane);
    area->set_access_name(u8"탐색");
    auto close { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"close" }, luil::text_button_config { .text = u8"닫기" }) };
    close->set_action(luil::ui_trigger::left_click, tagged_action(u8"close"));
    close->set_access_name(u8"패널 닫기");
    area->add(std::move(close));
    page->add(std::move(area));
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    luil::win32::uia_element_provider* const pane { root->make_element_provider({ kind_panel, u8"nav" }) };
    VARIANT type {};
    REQUIRE(pane->GetPropertyValue(UIA_ControlTypePropertyId, &type) == S_OK);
    REQUIRE(type.lVal == UIA_PaneControlTypeId);
    REQUIRE(read_text_property(*pane, UIA_NamePropertyId) == L"탐색");

    // 단추는 판 아래에 서고, 이름은 보이는 글이 아니라 앱이 단 이름이다.
    luil::win32::uia_element_provider* const button { root->make_element_provider({ kind_item, u8"close" }) };
    REQUIRE(read_text_property(*button, UIA_NamePropertyId) == L"패널 닫기");
    IRawElementProviderFragment* parent { nullptr };
    REQUIRE(button->Navigate(NavigateDirection_Parent, &parent) == S_OK);
    REQUIRE(parent != nullptr);
    REQUIRE(static_cast<luil::win32::uia_element_provider*>(parent)->element_id() == luil::ui_element_id { kind_panel, u8"nav" });
    parent->Release();
    IRawElementProviderFragment* first { nullptr };
    REQUIRE(root->Navigate(NavigateDirection_FirstChild, &first) == S_OK);
    REQUIRE(static_cast<luil::win32::uia_element_provider*>(first)->element_id() == luil::ui_element_id { kind_panel, u8"nav" });
    first->Release();

    button->Release();
    pane->Release();
    root->Release();
}

TEST_CASE("A sortable header item serves Invoke with its sort status and a column grip sets an absolute width", "[win32][uia][table-access]")
{
    fake_uia_host host {};
    luil::table_config config {};
    config.owner = u8"files";
    luil::table_column name {};
    name.key = u8"name";
    name.header = u8"이름";
    name.width = 120.0f;
    name.min_width = 50.0f;
    name.sort = luil::sort_direction::descending;
    luil::table_column size {};
    size.key = u8"size";
    size.header = u8"크기";
    size.sortable = false;
    config.columns = { name, size };
    config.rows.items = { { .key = u8"a", .label = u8"a" } };
    config.cell_text = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column&) { return row.label; };
    config.sort_request = [](const std::u8string& column) { return luil::make_app_action(probe_intent { column }); };
    config.resize_column = [](const std::u8string&, const float delta) { return luil::make_app_action(probe_delta_intent { delta }); };
    config.resize_column_to = [](const std::u8string&, const float width) { return luil::make_app_action(probe_value_intent { width }); };
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::table_element>(std::move(config)), { 0.0f, 0.0f, 300.0f, 200.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    const std::u8string unit { u8"\u001f" };

    luil::win32::uia_element_provider* const header { root->make_element_provider({ luil::ui_element_kind::table_header_cell, u8"files" + unit + u8"name" }) };
    IUnknown* pattern { nullptr };
    REQUIRE(header->GetPatternProvider(UIA_InvokePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    pattern->Release();
    REQUIRE(read_text_property(*header, UIA_ItemStatusPropertyId) == luil::win32::utf8_to_utf16(luil::default_text::table_sorted_descending()).value.value());
    REQUIRE(read_text_property(*header, UIA_AriaPropertiesPropertyId) == L"sort=descending");
    REQUIRE(header->Invoke() == S_OK);
    REQUIRE(dispatched_tag(host) == u8"name");
    host.dispatched.clear();

    // 정렬할 수 없는 열의 머리글은 Invoke가 없다.
    luil::win32::uia_element_provider* const fixed { root->make_element_provider({ luil::ui_element_kind::table_header_cell, u8"files" + unit + u8"size" }) };
    IUnknown* none { nullptr };
    REQUIRE(fixed->GetPatternProvider(UIA_InvokePatternId, &none) == S_OK);
    REQUIRE(none == nullptr);

    // 열 경계 손잡이는 폭의 범위다. 값 정하기는 절대 폭 메시지다.
    luil::win32::uia_element_provider* const grip { root->make_element_provider({ luil::ui_element_kind::table_column_grip, u8"files" + unit + u8"name" }) };
    REQUIRE(grip->GetPatternProvider(UIA_RangeValuePatternId, &pattern) == S_OK);
    REQUIRE(pattern != nullptr);
    pattern->Release();
    double value { 0.0 };
    REQUIRE(grip->get_Value(&value) == S_OK);
    REQUIRE(value == 120.0);
    REQUIRE(grip->get_Minimum(&value) == S_OK);
    REQUIRE(value == 50.0);
    BOOL read_only { TRUE };
    REQUIRE(grip->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == FALSE);
    REQUIRE(grip->SetValue(180.0) == S_OK);
    REQUIRE(dispatched_value(host) == 180.0f);

    grip->Release();
    fixed->Release();
    header->Release();
    root->Release();
}

TEST_CASE("A header item holds its column position as a range that asks for a reorder", "[win32][uia][table-access]")
{
    fake_uia_host host {};
    luil::table_config config {};
    config.owner = u8"files";
    luil::table_column name {};
    name.key = u8"name";
    name.header = u8"이름";
    luil::table_column size {};
    size.key = u8"size";
    size.header = u8"크기";
    config.columns = { name, size };
    config.rows.items = { { .key = u8"a", .label = u8"a" } };
    config.cell_text = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column&) { return row.label; };
    config.reorder_column = [](const std::u8string& moved, const std::u8string& target) { return luil::make_app_action(probe_intent { moved + u8">" + target }); };
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::table_element>(std::move(config)), { 0.0f, 0.0f, 300.0f, 200.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    const std::u8string unit { u8"\u001f" };

    luil::win32::uia_element_provider* const position { root->make_element_provider({ luil::ui_element_kind::table_column_position, u8"files" + unit + u8"name" }) };
    REQUIRE(read_text_property(*position, UIA_NamePropertyId) == L"이름");
    VARIANT type {};
    REQUIRE(position->GetPropertyValue(UIA_ControlTypePropertyId, &type) == S_OK);
    REQUIRE(type.lVal == UIA_SliderControlTypeId);
    double value { 0.0 };
    REQUIRE(position->get_Value(&value) == S_OK);
    REQUIRE(value == 1.0);
    REQUIRE(position->get_Maximum(&value) == S_OK);
    REQUIRE(value == 2.0);
    REQUIRE(position->SetValue(3.0) == E_INVALIDARG);
    REQUIRE(position->SetValue(2.0) == S_OK);
    REQUIRE(dispatched_tag(host) == u8"name>size");

    // 머리글 칸 아래의 값이다.
    IRawElementProviderFragment* parent { nullptr };
    REQUIRE(position->Navigate(NavigateDirection_Parent, &parent) == S_OK);
    REQUIRE(parent != nullptr);
    REQUIRE(static_cast<luil::win32::uia_element_provider*>(parent)->element_id() == luil::ui_element_id { luil::ui_element_kind::table_header_cell, u8"files" + unit + u8"name" });

    parent->Release();
    position->Release();
    root->Release();
}

TEST_CASE("Reorderable rows and tabs announce the keys that move them", "[win32][uia][move-keys]")
{
    fake_uia_host host {};
    auto* const root { new luil::win32::uia_root_provider { host } };
    // 없는 단축키는 빈 값(VT_EMPTY)으로 답한다. 그러면 UIA가 기본값(빈 글)을 준다.
    const auto keys_of = [root](const luil::ui_element_id& id) -> std::wstring {
        luil::win32::uia_element_provider* const item { root->make_element_provider(id) };
        VARIANT value {};
        REQUIRE(item->GetPropertyValue(UIA_AcceleratorKeyPropertyId, &value) == S_OK);
        item->Release();
        if (value.vt == VT_EMPTY)
            return {};
        REQUIRE(value.vt == VT_BSTR);
        std::wstring text { value.bstrVal, SysStringLen(value.bstrVal) };
        static_cast<void>(VariantClear(&value));
        return text;
    };
    const auto row = [](const char8_t* const key) { return luil::ui_element_id { luil::ui_element_kind::list_row, key }; };
    const auto tab = [](const char8_t* const key) { return luil::ui_element_id { luil::ui_element_kind::tab, key }; };
    const auto show = [&host](std::unique_ptr<luil::ui_element> element) {
        host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(element), { 0.0f, 0.0f, 800.0f, 200.0f }, 1.0f));
    };
    const auto reorder = [](const std::u8string& moved, const std::u8string&) { return luil::make_app_action(probe_intent { moved }); };

    luil::list_config list {};
    list.owner = u8"list";
    list.row_height = 20.0f;
    for (const char8_t* const key : { u8"a", u8"b", u8"c" })
        list.items.push_back({ .key = key, .label = key });
    list.reorder = reorder;
    show(std::make_unique<luil::list_element>(list));
    // 지금 옮길 수 있는 쪽만 알린다. 끝의 행은 한쪽뿐이다.
    CHECK(keys_of(row(u8"a")) == L"Ctrl+Shift+Down");
    CHECK(keys_of(row(u8"b")) == L"Ctrl+Shift+Up Ctrl+Shift+Down");
    CHECK(keys_of(row(u8"c")) == L"Ctrl+Shift+Up");

    // 비활성 행은 초점을 받지 못해 키가 닿지 않는다.
    luil::list_config disabled { list };
    disabled.items[1].enabled = false;
    show(std::make_unique<luil::list_element>(disabled));
    CHECK(keys_of(row(u8"b")).empty());

    // 키를 끈 목록은 옮길 수 있어도(끌기, 보조 기술의 명령) 듣지 않는 키를 알리지 않는다.
    luil::list_config silent { list };
    silent.reorder_keys = false;
    show(std::make_unique<luil::list_element>(silent));
    REQUIRE(host.tree->find(row(u8"b"))->accessibility().move.has_value());
    CHECK(keys_of(row(u8"b")).empty());

    // 옮길 수 없는 목록과 행이 하나뿐인 목록이다.
    luil::list_config fixed { list };
    fixed.reorder = {};
    show(std::make_unique<luil::list_element>(fixed));
    CHECK(keys_of(row(u8"b")).empty());
    luil::list_config single { list };
    single.items.resize(1);
    show(std::make_unique<luil::list_element>(single));
    CHECK(keys_of(row(u8"a")).empty());

    // 탭은 가로로 옮긴다.
    luil::tab_bar_config tabs {};
    tabs.owner = u8"tabs";
    for (const char8_t* const key : { u8"a", u8"b", u8"c" })
        tabs.items.push_back({ .key = key, .label = key });
    tabs.select = [](const std::u8string& key) { return luil::make_app_action(probe_intent { key }); };
    tabs.reorder = reorder;
    show(std::make_unique<luil::tab_bar_element>(tabs));
    CHECK(keys_of(tab(u8"a")) == L"Ctrl+Shift+Right");
    CHECK(keys_of(tab(u8"b")) == L"Ctrl+Shift+Left Ctrl+Shift+Right");
    CHECK(keys_of(tab(u8"c")) == L"Ctrl+Shift+Left");
    root->Release();
}

TEST_CASE("Menu items expose mixed checks, accelerator keys, details and captions", "[win32][uia][menu-detail]")
{
    fake_uia_host host {};
    luil::menu_config config {};
    config.owner = u8"view";
    luil::menu_item_config caption { .key = u8"columns", .label = u8"표시할 열" };
    caption.kind = luil::menu_item_kind::header;
    config.items.push_back(std::move(caption));
    config.items.push_back({ .key = u8"all", .label = u8"모두 선택", .kind = luil::menu_item_kind::check, .shortcut_text = u8"Ctrl+A", .mixed = true });
    config.items.push_back({ .key = u8"size", .label = u8"크기", .shortcut_text = u8"12개", .trailing_kind = luil::menu_trailing_kind::detail });
    luil::menu_item_config locked { .key = u8"locked", .label = u8"잠긴 열", .enabled = false };
    locked.description = u8"먼저 폴더를 열어야 합니다";
    config.items.push_back(std::move(locked));
    config.select = [](const std::u8string& key) { return luil::make_app_action(probe_intent { key }); };
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::menu_element>(std::move(config)), { 0.0f, 0.0f, 240.0f, 160.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };

    // 묶음 제목은 메뉴 항목이 아니라 글이다.
    luil::win32::uia_element_provider* const header { root->make_element_provider({ luil::ui_element_kind::menu_header, u8"columns" }) };
    VARIANT type {};
    REQUIRE(header->GetPropertyValue(UIA_ControlTypePropertyId, &type) == S_OK);
    REQUIRE(type.lVal == UIA_TextControlTypeId);
    REQUIRE(read_text_property(*header, UIA_NamePropertyId) == L"표시할 열");

    // 일부 켜진 체크는 Indeterminate이고, 오른쪽 글은 단축키다.
    luil::win32::uia_element_provider* const all { root->make_element_provider({ luil::ui_element_kind::menu_item, u8"all" }) };
    ToggleState state { ToggleState_Off };
    REQUIRE(all->get_ToggleState(&state) == S_OK);
    REQUIRE(state == ToggleState_Indeterminate);
    REQUIRE(read_text_property(*all, UIA_AcceleratorKeyPropertyId) == L"Ctrl+A");

    // 부가 정보는 단축키가 아니라 도움말이다.
    luil::win32::uia_element_provider* const size { root->make_element_provider({ luil::ui_element_kind::menu_item, u8"size" }) };
    VARIANT accelerator {};
    REQUIRE(size->GetPropertyValue(UIA_AcceleratorKeyPropertyId, &accelerator) == S_OK);
    REQUIRE(accelerator.vt == VT_EMPTY);
    REQUIRE(read_text_property(*size, UIA_HelpTextPropertyId) == L"12개");

    // 설명은 꺼진 항목에서도 도움말로 읽힌다.
    luil::win32::uia_element_provider* const disabled { root->make_element_provider({ luil::ui_element_kind::menu_item, u8"locked" }) };
    REQUIRE(read_text_property(*disabled, UIA_HelpTextPropertyId) == L"먼저 폴더를 열어야 합니다");

    disabled->Release();
    size->Release();
    all->Release();
    header->Release();
    root->Release();
}

TEST_CASE("A list header row reads as a header with no selection and no place in the set", "[win32][uia][virtual][item-role]")
{
    luil::virtual_list_config config {};
    config.owner = u8"groups";
    config.row_height = 20.0f;
    config.items = { { u8"recent", u8"Recent" }, { u8"a", u8"a" }, { u8"rule", u8"" }, { u8"b", u8"b" } };
    config.items[0].role = luil::access_role::header;
    config.items[1].enabled = false;
    config.items[2].role = luil::access_role::separator;
    config.select = [](const std::u8string& key) { return luil::make_app_action(long_list_intent { u8"select", key }); };
    fake_uia_host host {};
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const header { root->make_element_provider(luil::virtual_list_row_id(u8"groups", u8"recent")) };
    auto* const rule { root->make_element_provider(luil::virtual_list_row_id(u8"groups", u8"rule")) };
    auto* const b { root->make_element_provider(luil::virtual_list_row_id(u8"groups", u8"b")) };

    REQUIRE(read_int_property(*header, UIA_ControlTypePropertyId) == UIA_HeaderControlTypeId);
    REQUIRE(read_text_property(*header, UIA_NamePropertyId) == L"Recent");
    REQUIRE_FALSE(serves_pattern(*header, UIA_SelectionItemPatternId));
    REQUIRE_FALSE(serves_pattern(*header, UIA_InvokePatternId));
    VARIANT position {};
    REQUIRE(header->GetPropertyValue(UIA_PositionInSetPropertyId, &position) == S_OK);
    REQUIRE(position.vt == VT_EMPTY);
    VARIANT size {};
    REQUIRE(header->GetPropertyValue(UIA_SizeOfSetPropertyId, &size) == S_OK);
    REQUIRE(size.vt == VT_EMPTY);

    REQUIRE(read_int_property(*rule, UIA_ControlTypePropertyId) == UIA_SeparatorControlTypeId);
    REQUIRE_FALSE(serves_pattern(*rule, UIA_SelectionItemPatternId));

    // 비활성 항목은 고름 상태가 거짓이다. 속성이 없는 제목과 구분 줄은 이 검색에서 빠진다.
    auto* const list { root->make_element_provider({ luil::ui_element_kind::virtual_list, u8"groups" }) };
    auto* const disabled { find_item(*list, nullptr, UIA_SelectionItemIsSelectedPropertyId, bool_variant(false)) };
    REQUIRE(disabled != nullptr);
    REQUIRE(disabled->element_id() == luil::virtual_list_row_id(u8"groups", u8"a"));
    REQUIRE(serves_pattern(*disabled, UIA_SelectionItemPatternId));
    REQUIRE(disabled->Select() == static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED));
    REQUIRE(host.dispatched.empty());
    auto* const next { find_item(*list, disabled, UIA_SelectionItemIsSelectedPropertyId, bool_variant(false)) };
    REQUIRE(next != nullptr);
    REQUIRE(next->element_id() == b->element_id());
    next->Release();
    disabled->Release();
    list->Release();

    // 항목은 항목만 센다 — 넷 중 넷째가 아니라 둘 중 둘째다.
    REQUIRE(read_int_property(*b, UIA_ControlTypePropertyId) == UIA_ListItemControlTypeId);
    REQUIRE(serves_pattern(*b, UIA_SelectionItemPatternId));
    REQUIRE(read_int_property(*b, UIA_PositionInSetPropertyId) == 2);
    REQUIRE(read_int_property(*b, UIA_SizeOfSetPropertyId) == 2);

    b->Release();
    rule->Release();
    header->Release();
    root->Release();
}

TEST_CASE("A cached child cannot be invoked after its parent becomes an access leaf", "[win32][uia][access-leaf]")
{
    // 구조인 부모 아래 단추 하나다. 두 tree는 부모가 잎인지만 다르다.
    const auto make_leaf_tree = [](const bool leaf) {
        auto section { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"section" }) };
        section->set_access_leaf(leaf);
        auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"child" }, luil::text_button_config { .text = u8"Child" }) };
        button->set_action(luil::ui_trigger::left_click, tagged_action(u8"child"));
        section->add(std::move(button));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(section), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    };
    fake_uia_host host {};
    host.tree = make_leaf_tree(false);
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const child { root->make_element_provider({ kind_item, u8"child" }) };
    // 잎이 아니면 구조인 부모가 접혀 자식이 표면 root 바로 아래에 선다.
    REQUIRE(walk_children(*root, true) == std::vector<std::u8string> { u8"child" });
    REQUIRE(child->Invoke() == S_OK);
    host.dispatched.clear();

    // 구조 잎은 가지째 빠진다 — 클라이언트가 표면 root에서 내려가 닿을 자식이 없다.
    host.tree = make_leaf_tree(true);
    REQUIRE(walk_children(*root, true).empty());
    CHECK(child->Invoke() == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    CHECK(child->SetFocus() == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    VARIANT value {};
    CHECK(child->GetPropertyValue(UIA_NamePropertyId, &value) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    CHECK(host.dispatched.empty());
    CHECK(host.focus_requested == luil::ui_element_id {});

    // 잎을 풀면 쥐고 있던 provider가 다시 선다 — 막은 것은 잎 표식 하나다.
    host.tree = make_leaf_tree(false);
    CHECK(walk_children(*root, true) == std::vector<std::u8string> { u8"child" });
    CHECK(child->Invoke() == S_OK);
    child->Release();
    root->Release();
}

TEST_CASE("An access leaf with a role exposes no children and takes the focus of its descendants", "[win32][uia][access-leaf]")
{
    // 이름 있고 누를 수 있는 카드(기본 역할이 단추다) 안에 단추 하나, 카드 옆에 단추 하나다.
    const auto make_card_tree = [](const bool leaf) {
        auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        auto card { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"card" }) };
        card->set_access_name(u8"Card");
        card->set_action(luil::ui_trigger::left_click, tagged_action(u8"card"));
        card->set_access_leaf(leaf);
        card->add(std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"inner" }, luil::text_button_config { .text = u8"Inner" }));
        page->add(std::move(card));
        page->add(std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_item, u8"next" }, luil::text_button_config { .text = u8"Next" }));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
    };
    // 표면 root가 답하는 초점 요소의 owner다. 초점이 없으면 비어 있다.
    const auto focused_owner = [](luil::win32::uia_root_provider& provider) {
        IRawElementProviderFragment* focused { nullptr };
        REQUIRE(provider.GetFocus(&focused) == S_OK);
        if (focused == nullptr)
            return std::u8string {};
        auto* const element { static_cast<luil::win32::uia_element_provider*>(focused) };
        std::u8string owner { element->element_id().owner };
        element->Release();
        return owner;
    };
    const auto has_keyboard_focus = [](luil::win32::uia_element_provider& provider) {
        VARIANT value {};
        REQUIRE(provider.GetPropertyValue(UIA_HasKeyboardFocusPropertyId, &value) == S_OK);
        REQUIRE(value.vt == VT_BOOL);
        return value.boolVal == VARIANT_TRUE;
    };
    const luil::ui_element_id inner { kind_item, u8"inner" };

    fake_uia_host host {};
    host.tree = make_card_tree(false);
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const card { root->make_element_provider({ kind_panel, u8"card" }) };

    // 잎이 아니면 안쪽 단추가 카드의 자식이고 초점도 그 단추의 것이다.
    //  - 실제 표면은 논리 초점을 이 매핑에 통과시켜 답한다 (`window_surface::accessibility_focus`). 대역도 같은 길로 정한다.
    REQUIRE(walk_children(*root, true) == std::vector<std::u8string> { u8"card", u8"next" });
    REQUIRE(walk_children(*card, true) == std::vector<std::u8string> { u8"inner" });
    host.focus = luil::access_focus_target(*host.tree, inner);
    REQUIRE(focused_owner(*root) == u8"inner");
    REQUIRE_FALSE(has_keyboard_focus(*card));

    // 잎이면 카드는 제자리에 서고 그 아래로는 내려갈 수 없다.
    host.tree = make_card_tree(true);
    REQUIRE(walk_children(*root, true) == std::vector<std::u8string> { u8"card", u8"next" });
    IRawElementProviderFragment* first { nullptr };
    REQUIRE(card->Navigate(NavigateDirection_FirstChild, &first) == S_OK);
    REQUIRE(first == nullptr);
    IRawElementProviderFragment* last { nullptr };
    REQUIRE(card->Navigate(NavigateDirection_LastChild, &last) == S_OK);
    REQUIRE(last == nullptr);

    // 안쪽 단추에 선 논리 초점은 잎이 받는다. 클라이언트는 초점 요소로 카드를 받고 카드가 초점을 가졌다고 읽는다.
    host.focus = luil::access_focus_target(*host.tree, inner);
    REQUIRE(focused_owner(*root) == u8"card");
    REQUIRE(has_keyboard_focus(*card));
    // 매핑 없이 안쪽 id를 그대로 답하면 클라이언트에게는 초점이 사라진다 — 표면이 매핑을 거쳐야 하는 까닭이다.
    host.focus = inner;
    REQUIRE(focused_owner(*root).empty());
    REQUIRE_FALSE(has_keyboard_focus(*card));

    // 접힌 구조 요소에 선 초점은 알릴 자리가 없다.
    host.focus = luil::access_focus_target(*host.tree, { kind_panel, u8"root" });
    REQUIRE(host.focus == luil::ui_element_id {});
    REQUIRE(focused_owner(*root).empty());

    card->Release();
    root->Release();
}

TEST_CASE("A folded child cannot be rediscovered through its text range or child window", "[win32][uia][access-leaf]")
{
    fake_uia_host host {};
    host.tree = make_note_tree({ .text = u8"note" });
    host.embedding = { kind_item, u8"note" };
    host.embedded_window = HWND_MESSAGE;
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const note { root->make_element_provider(host.embedding) };
    ITextRangeProvider* range { nullptr };
    REQUIRE(note->get_DocumentRange(&range) == S_OK);
    REQUIRE(range != nullptr);
    REQUIRE(range_text(*range) == L"note");

    host.tree = make_note_tree({ .text = u8"note" }, true);
    IRawElementProviderSimple* enclosing { nullptr };
    CHECK(range->GetEnclosingElement(&enclosing) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    CHECK(enclosing == nullptr);
    BSTR text { nullptr };
    CHECK(range->GetText(-1, &text) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    CHECK(text == nullptr);
    // 접힌 자식의 창은 자식의 provider가 아니라 빈 provider가 받는다 — 창이 root의 자식으로 되살아나지 않는다.
    IRawElementProviderSimple* overridden { nullptr };
    CHECK(root->GetOverrideProviderForHwnd(host.embedded_window, &overridden) == S_OK);
    REQUIRE(overridden != nullptr);
    IRawElementProviderSimple2* element { nullptr };
    CHECK(overridden->QueryInterface(__uuidof(IRawElementProviderSimple2), reinterpret_cast<void**>(&element)) == E_NOINTERFACE);
    overridden->Release();
    range->Release();
    note->Release();
    root->Release();
}

TEST_CASE("Folding an accessible list also hides its unbuilt rows", "[win32][uia][virtual][access-leaf]")
{
    fake_uia_host host {};
    host.tree = make_long_list_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const list { root->make_element_provider({ luil::ui_element_kind::virtual_list, u8"files" }) };
    VARIANT name { text_variant(L"item503") };
    auto* const distant { find_item(*list, nullptr, UIA_NamePropertyId, name) };
    static_cast<void>(VariantClear(&name));
    REQUIRE(distant != nullptr);
    REQUIRE(host.tree->find(distant->element_id()) == nullptr);
    REQUIRE(read_text_property(*distant, UIA_NamePropertyId) == L"item503");

    // 같은 키가 새 모델에 있어도 목록이 잎이 되면 기존 참조로 읽거나 실행할 수 없다.
    host.tree = make_long_list_tree(0.0f, true);
    REQUIRE_FALSE(serves_pattern(*list, UIA_ItemContainerPatternId));
    REQUIRE(read_selection(*list).empty());
    VARIANT value {};
    CHECK(distant->GetPropertyValue(UIA_NamePropertyId, &value) == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    CHECK(distant->Select() == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    CHECK(distant->Realize() == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));
    CHECK(host.dispatched.empty());

    host.tree = make_long_list_tree();
    CHECK(read_text_property(*distant, UIA_NamePropertyId) == L"item503");
    distant->Release();
    list->Release();
    root->Release();
}

TEST_CASE("The highlighted item of an open menu is the focused element a client reads and hears", "[win32][uia][menu]")
{
    luil::menu_config menu {};
    menu.items = { { .key = u8"new", .label = u8"New" }, { .key = u8"open", .label = u8"Open" } };
    fake_uia_host host {};
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::menu_element>(std::move(menu)), { 0.0f, 0.0f, 160.0f, 80.0f }, 1.0f));
    // 실제 표면이 답하는 그 규칙으로 정한다 (`window_surface::accessibility_focus`).
    luil::interaction_snapshot interaction {};
    interaction.menu_highlight = { luil::ui_element_kind::menu_item, u8"open" };
    host.focus = luil::access_announced_focus(*host.tree, interaction);

    auto* const root { new luil::win32::uia_root_provider { host } };
    recording_event_sink events {};
    events.root = root;
    root->set_event_sink_for_test(events);
    auto* const opened { root->make_element_provider(interaction.menu_highlight) };
    auto* const other { root->make_element_provider({ luil::ui_element_kind::menu_item, u8"new" }) };
    const auto flag = [](luil::win32::uia_element_provider& provider, const PROPERTYID property) {
        VARIANT value {};
        REQUIRE(provider.GetPropertyValue(property, &value) == S_OK);
        REQUIRE(value.vt == VT_BOOL);
        return value.boolVal == VARIANT_TRUE;
    };

    IRawElementProviderFragment* focused { nullptr };
    REQUIRE(root->GetFocus(&focused) == S_OK);
    REQUIRE(focused != nullptr);
    REQUIRE(static_cast<luil::win32::uia_element_provider*>(focused)->element_id() == interaction.menu_highlight);
    focused->Release();
    REQUIRE(flag(*opened, UIA_HasKeyboardFocusPropertyId));
    REQUIRE(flag(*opened, UIA_IsKeyboardFocusablePropertyId));
    REQUIRE_FALSE(flag(*other, UIA_HasKeyboardFocusPropertyId));
    REQUIRE_FALSE(flag(*other, UIA_IsKeyboardFocusablePropertyId));

    root->announce_focus(host.focus);
    REQUIRE(events.records.size() == 1u);
    REQUIRE(events.records.front().kind == u8"focus");
    REQUIRE(events.records.front().owner == u8"open");

    opened->Release();
    other->Release();
    root->Release();
}

TEST_CASE("A surface speaks its focus again after lending it to a menu highlight elsewhere", "[win32][uia][menu]")
{
    const luil::ui_element_id field { kind_item, u8"field" };
    const luil::ui_element_id item { luil::ui_element_kind::menu_item, u8"open" };
    luil::ui_element_id announced {};

    REQUIRE(luil::win32::take_focus_announcement(announced, field, false) == field);
    REQUIRE(luil::win32::take_focus_announcement(announced, field, false) == luil::ui_element_id {});
    // 다른 표면의 메뉴가 강조를 알리는 동안은 말하지 않는다.
    REQUIRE(luil::win32::take_focus_announcement(announced, field, true) == luil::ui_element_id {});
    REQUIRE(luil::win32::take_focus_announcement(announced, field, true) == luil::ui_element_id {});
    REQUIRE(luil::win32::take_focus_announcement(announced, field, false) == field);
    // 강조가 이 표면에 서면 항목을 알린다. 알릴 것이 없어지면 낼 것이 없고, 다시 서면 다시 알린다.
    REQUIRE(luil::win32::take_focus_announcement(announced, item, false) == item);
    REQUIRE(luil::win32::take_focus_announcement(announced, {}, false) == luil::ui_element_id {});
    REQUIRE(luil::win32::take_focus_announcement(announced, item, false) == item);
}

TEST_CASE("An unbuilt row keeps its runtime id however many other ids are asked about", "[win32][uia][virtual]")
{
    fake_uia_host host {};
    host.tree = make_long_list_tree();
    auto* const root { new luil::win32::uia_root_provider { host } };
    auto* const list { root->make_element_provider({ luil::ui_element_kind::virtual_list, u8"files" }) };
    VARIANT name { text_variant(L"item503") };
    auto* const distant { find_item(*list, nullptr, UIA_NamePropertyId, name) };
    static_cast<void>(VariantClear(&name));
    REQUIRE(distant != nullptr);
    const luil::ui_element_id id { distant->element_id() };
    REQUIRE(host.tree->find(id) == nullptr);
    const std::vector<int> first { runtime_id_of(*distant) };

    for (std::size_t row { 0 }; row < 1000u; ++row)
    {
        auto* const other { root->make_element_provider({ luil::ui_element_kind::virtual_list_row, numbered_owner(u8"item", row) }) };
        static_cast<void>(runtime_id_of(*other));
        other->Release();
    }
    REQUIRE(runtime_id_of(*distant) == first);

    // 스크롤해 그 행이 지어진 뒤에 container 없이 만든 provider도 같은 요소라고 답한다.
    host.tree = make_long_list_tree(503.0f * 20.0f);
    REQUIRE(host.tree->find(id) != nullptr);
    auto* const built { root->make_element_provider(id) };
    REQUIRE(runtime_id_of(*built) == first);
    REQUIRE(runtime_id_of(*distant) == first);

    built->Release();
    distant->Release();
    list->Release();
    root->Release();
}

TEST_CASE("Runtime ids of cells are told apart by their table and from rows", "[win32][uia][grid]")
{
    fake_uia_host host {};
    auto* const root { new luil::win32::uia_root_provider { host } };
    const luil::ui_element_id cell { luil::ui_element_kind::table_cell, u8"row1\u001fpath" };
    const auto id_of = [&](const luil::ui_element_id& id, const luil::ui_element_id& container) {
        auto* const provider { root->make_element_provider(id, container) };
        std::vector<int> identifiers { runtime_id_of(*provider) };
        provider->Release();
        return identifiers;
    };
    const luil::ui_element_id first { luil::ui_element_kind::virtual_list, u8"first" };
    const luil::ui_element_id second { luil::ui_element_kind::virtual_list, u8"second" };

    REQUIRE(id_of(cell, first) == id_of(cell, first));
    REQUIRE(id_of(cell, first) != id_of(cell, second));
    REQUIRE(id_of(cell, first) != id_of({ luil::ui_element_kind::virtual_list_row, cell.owner }, {}));
    // 표 이름과 칸 키의 경계가 옮겨 가도 같은 값이 되지 않는다.
    REQUIRE(id_of({ luil::ui_element_kind::table_cell, u8"bc" }, { luil::ui_element_kind::virtual_list, u8"a" })
        != id_of({ luil::ui_element_kind::table_cell, u8"c" }, { luil::ui_element_kind::virtual_list, u8"ab" }));

    root->Release();
}

namespace {
    // 지어지지 않은 항목의 행이 값을 가진 앱 모델이다. 라이브러리의 가상 목록 행은 상태와 값을 싣지 않으므로
    // 앱이 만든 container가 있어야 그 갈래를 지난다.
    class valued_row final : public luil::ui_element
    {
    public:
        valued_row(luil::ui_element_id id, const luil::access_role role)
            : ui_element { std::move(id) }
            , role_ { role }
        {
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] luil::access_info accessibility() const override
        {
            luil::access_info info {};
            info.role = role_;
            info.name = u8"row";
            info.value = u8"nine";
            if (role_ != luil::access_role::edit)
            {
                info.checked = true;
                info.range = luil::access_range { .minimum = 0.0f, .maximum = 10.0f, .value = 4.0f, .step = 1.0f, .page = 5.0f };
            }
            return info;
        }

        [[nodiscard]] std::optional<std::vector<luil::input_action>> access_actions(const luil::access_request& request) const override
        {
            if (request.command != luil::access_command::set_value)
                return std::nullopt;
            return std::vector<luil::input_action> { luil::make_app_action(probe_value_intent { request.value }) };
        }

    private:
        luil::access_role role_;
    };

    class valued_list final : public luil::ui_element
        , private luil::access_item_model
    {
    public:
        valued_list()
            : ui_element { { kind_panel, u8"valued" } }
        {
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] luil::access_info accessibility() const override
        {
            luil::access_info info {};
            info.role = luil::access_role::list;
            return info;
        }

        [[nodiscard]] const luil::access_item_model* access_items() const noexcept override
        {
            return this;
        }

    private:
        [[nodiscard]] std::size_t access_item_count() const noexcept override
        {
            return 2u;
        }
        [[nodiscard]] luil::ui_element_id access_item_id(const std::size_t index) const override
        {
            if (index == 0u)
                return { kind_item, u8"check" };
            return index == 1u ? luil::ui_element_id { kind_item, u8"text" } : luil::ui_element_id {};
        }
        [[nodiscard]] std::optional<std::size_t> access_item_index(const luil::ui_element_id& id) const override
        {
            for (std::size_t index { 0 }; index < access_item_count(); ++index)
                if (access_item_id(index) == id)
                    return index;
            return std::nullopt;
        }
        [[nodiscard]] std::u8string_view access_item_name(std::size_t) const override
        {
            return u8"row";
        }
        [[nodiscard]] std::vector<std::size_t> access_selected_indices() const override
        {
            return {};
        }
        [[nodiscard]] luil::access_item_position access_item_position_of(std::size_t) const override
        {
            return {};
        }
        [[nodiscard]] std::unique_ptr<luil::ui_element> access_item_probe(const std::size_t index) const override
        {
            if (index >= access_item_count())
                return nullptr;
            return std::make_unique<valued_row>(access_item_id(index), index == 0u ? luil::access_role::check_box : luil::access_role::edit);
        }
        [[nodiscard]] std::optional<std::vector<luil::input_action>> access_realize(std::size_t) const override
        {
            return std::nullopt;
        }
    };
}

TEST_CASE("The pattern an unbuilt model item advertises answers its value", "[win32][uia][virtual]")
{
    fake_uia_host host {};
    host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<valued_list>(), { 0.0f, 0.0f, 100.0f, 100.0f }, 1.0f));
    auto* const root { new luil::win32::uia_root_provider { host } };
    const luil::ui_element_id list { kind_panel, u8"valued" };
    auto* const check { root->make_element_provider({ kind_item, u8"check" }, list) };
    REQUIRE(serves_pattern(*check, UIA_TogglePatternId));
    REQUIRE(serves_pattern(*check, UIA_RangeValuePatternId));
    REQUIRE(serves_pattern(*check, UIA_ValuePatternId));

    ToggleState state { ToggleState_Off };
    REQUIRE(check->get_ToggleState(&state) == S_OK);
    REQUIRE(state == ToggleState_On);
    double number { 0.0 };
    REQUIRE(check->get_Value(&number) == S_OK);
    REQUIRE(number == 4.0);
    REQUIRE(check->get_Maximum(&number) == S_OK);
    REQUIRE(number == 10.0);
    REQUIRE(check->get_Minimum(&number) == S_OK);
    REQUIRE(number == 0.0);
    REQUIRE(check->get_LargeChange(&number) == S_OK);
    REQUIRE(number == 5.0);
    REQUIRE(check->get_SmallChange(&number) == S_OK);
    REQUIRE(number == 1.0);
    BSTR text { nullptr };
    REQUIRE(check->get_Value(&text) == S_OK);
    REQUIRE(std::wstring_view { text } == L"nine");
    SysFreeString(text);
    BOOL read_only { TRUE };
    REQUIRE(check->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == FALSE);
    REQUIRE(check->SetValue(7.0) == S_OK);
    REQUIRE(host.dispatched.size() == 1u);

    // 글은 지어진 칸에만 쓸 수 있다. 읽기 전용이라 답하고 문서 패턴은 내걸지 않는다.
    auto* const editor { root->make_element_provider({ kind_item, u8"text" }, list) };
    REQUIRE(serves_pattern(*editor, UIA_ValuePatternId));
    REQUIRE_FALSE(serves_pattern(*editor, UIA_TextPatternId));
    REQUIRE(editor->get_IsReadOnly(&read_only) == S_OK);
    REQUIRE(read_only == TRUE);
    CHECK(editor->SetValue(L"typed") == static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE));

    editor->Release();
    check->Release();
    root->Release();
}

TEST_CASE("A focused text box raises text and selection events when its caret or text moves", "[win32][uia][text]")
{
    fake_uia_host host {};
    auto* const root { new luil::win32::uia_root_provider { host } };
    recording_event_sink events {};
    events.root = root;
    root->set_event_sink_for_test(events);
    const luil::ui_element_id note { kind_item, u8"note" };
    const auto show = [&](luil::text_input_view value) {
        host.tree = make_note_tree(std::move(value));
        root->announce_text(note);
    };
    const auto kinds = [&] {
        std::vector<std::u8string> out {};
        for (const auto& record : events.records)
        {
            REQUIRE(record.owner == u8"note");
            out.push_back(record.kind);
        }
        events.records.clear();
        return out;
    };

    // 처음 본 칸은 기억만 한다. 기준선이 선 뒤에는 덮어 세우지 않는다.
    host.tree = make_note_tree({ .text = u8"ab", .caret = 2u, .anchor = 2u });
    root->seed_text(note);
    host.tree = make_note_tree({ .text = u8"ab", .caret = 1u, .anchor = 1u });
    root->seed_text(note);
    REQUIRE(events.records.empty());
    root->announce_text(note);
    REQUIRE(kinds() == std::vector<std::u8string> { u8"caret" });

    show({ .text = u8"ab", .caret = 1u, .anchor = 1u });
    REQUIRE(kinds().empty());
    show({ .text = u8"ab", .caret = 2u, .anchor = 0u });
    REQUIRE(kinds() == std::vector<std::u8string> { u8"caret" });
    show({ .text = u8"abc", .caret = 3u, .anchor = 3u });
    REQUIRE(kinds() == std::vector<std::u8string> { u8"text", u8"caret" });
    // caret이 그대로인 채 뒤 글자를 지워도 선택 사건이 함께 간다.
    show({ .text = u8"abc", .caret = 1u, .anchor = 1u });
    events.records.clear();
    show({ .text = u8"ac", .caret = 1u, .anchor = 1u });
    REQUIRE(kinds() == std::vector<std::u8string> { u8"text", u8"caret" });
    // 조합 중인 글은 조합 문서로 견준다.
    show({ .text = u8"ac", .caret = 1u, .anchor = 1u, .composing = true, .composition_text = u8"a가c", .composition_caret = 4u });
    REQUIRE(kinds() == std::vector<std::u8string> { u8"text", u8"caret" });

    // 초점이 떠났다 돌아오면 처음 본 칸이다.
    root->announce_text({});
    show({ .text = u8"zz", .caret = 0u, .anchor = 0u });
    REQUIRE(kinds().empty());
    root->Release();
}

TEST_CASE("A secret box raises no text events", "[win32][uia][text]")
{
    fake_uia_host host {};
    auto* const root { new luil::win32::uia_root_provider { host } };
    recording_event_sink events {};
    events.root = root;
    root->set_event_sink_for_test(events);
    const luil::ui_element_id note { kind_item, u8"note" };
    for (const std::size_t caret : { 0u, 1u, 2u })
    {
        auto page { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        page->add(std::make_unique<luil::text_input_element>(note, luil::text_input_view { .text = u8"pw", .caret = caret, .anchor = caret }, luil::text_input_config { .secret = true }));
        host.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(page), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f));
        root->announce_text(note);
    }
    REQUIRE(events.records.empty());
    root->Release();
}

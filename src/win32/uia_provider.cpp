#include "win32/uia_provider.h"

#include "luil/text/case_fold.h"
#include "luil/text/text_edit.h"
#include "luil/text/utf8_text.h"
#include "luil/ui/commands.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/table_element.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/text_document.h"
#include "luil/ui/ui_interaction.h"
#include "ui/default_text.h"
#include "ui/line_fold.h"
#include "ui/visible_text_ranges.h"
#include "win32/utf8.h"

#include <uiautomation.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <limits>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace luil::win32 {
    namespace {
        // 어휘의 역할을 UIA ControlType으로 옮기는 표다.
        // 여기 한 곳뿐이다 — 어휘는 platform을 모른다 (accessibility-design.md).
        [[nodiscard]] long control_type_for(const access_role role) noexcept
        {
            switch (role)
            {
            case access_role::button:
                return UIA_ButtonControlTypeId;
            case access_role::link:
                return UIA_HyperlinkControlTypeId;
            case access_role::check_box:
                return UIA_CheckBoxControlTypeId;
            case access_role::radio_button:
                return UIA_RadioButtonControlTypeId;
            // UIA에 스위치 ControlType이 없다.
            // Toggle 패턴을 단 단추가 그 관례다 (WinUI의 ToggleSwitch와 같다).
            case access_role::toggle_switch:
                return UIA_ButtonControlTypeId;
            case access_role::slider:
                return UIA_SliderControlTypeId;
            case access_role::scroll_bar:
                return UIA_ScrollBarControlTypeId;
            case access_role::progress:
                return UIA_ProgressBarControlTypeId;
            case access_role::handle:
                return UIA_ThumbControlTypeId;
            case access_role::image:
                return UIA_ImageControlTypeId;
            case access_role::edit:
                return UIA_EditControlTypeId;
            case access_role::combo_box:
                return UIA_ComboBoxControlTypeId;
            case access_role::list:
                return UIA_ListControlTypeId;
            case access_role::list_item:
                return UIA_ListItemControlTypeId;
            case access_role::header:
                return UIA_HeaderControlTypeId;
            case access_role::tab_list:
                return UIA_TabControlTypeId;
            case access_role::tab:
                return UIA_TabItemControlTypeId;
            // 라디오 묶음의 ControlType은 UIA에 따로 없다.
            // Group + Selection 패턴이 그 관례다.
            case access_role::radio_group:
                return UIA_GroupControlTypeId;
            case access_role::menu:
                return UIA_MenuControlTypeId;
            case access_role::menu_item:
                return UIA_MenuItemControlTypeId;
            case access_role::pane:
                return UIA_PaneControlTypeId;
            case access_role::group:
                return UIA_GroupControlTypeId;
            case access_role::title_bar:
                return UIA_TitleBarControlTypeId;
            case access_role::dialog:
                return UIA_WindowControlTypeId;
            // 알림 ControlType도 없다. 글로 두고 알림 성질은 뒤(LiveRegion)의 몫이다.
            case access_role::alert:
            case access_role::static_text:
            // 제목 ControlType도 없다. HeadingLevel 속성을 단 글이 그 관례다 (`heading_level_of`).
            case access_role::heading:
                return UIA_TextControlTypeId;
            case access_role::tree:
                return UIA_TreeControlTypeId;
            case access_role::tree_item:
                return UIA_TreeItemControlTypeId;
            // 행을 고르는 표라 DataGrid다 (`access_role::table`).
            case access_role::table:
                return UIA_DataGridControlTypeId;
            case access_role::data_item:
                return UIA_DataItemControlTypeId;
            case access_role::header_item:
                return UIA_HeaderItemControlTypeId;
            case access_role::tool_bar:
                return UIA_ToolBarControlTypeId;
            case access_role::separator:
                return UIA_SeparatorControlTypeId;
            case access_role::status_bar:
                return UIA_StatusBarControlTypeId;
            // 이동 길잡이에는 ControlType이 없다. Group에 navigation 랜드마크(LandmarkType)를 단다.
            case access_role::navigation:
                return UIA_GroupControlTypeId;
            case access_role::menu_bar:
                return UIA_MenuBarControlTypeId;
            default:
                return UIA_PaneControlTypeId;
            }
        }

        // 체크의 세 상태를 UIA ToggleState로 옮긴다. 일부(`access_info::mixed`)가 켬·끔보다 앞선다.
        [[nodiscard]] ToggleState toggle_state_of(const access_info& info) noexcept
        {
            if (info.mixed)
                return ToggleState_Indeterminate;
            return info.checked == true ? ToggleState_On : ToggleState_Off;
        }

        // Invoke를 내걸 자리인가.
        // **상태를 가진 것은 Invoke가 아니다** — UIA는 체크박스·라디오·펼침을
        // 그 상태의 패턴으로 실행하게 한다. 역할로도 가리는 이유는 텍스트 칸이
        // **hit를 흡수하려고** 빈 클릭 액션을 들고 있어서다: "누를 수 있다"만으로는
        // 걸러지지 않는다 (accessibility-action-design.md).
        [[nodiscard]] bool invokable(const access_info& info) noexcept
        {
            if (info.checked.has_value() || info.selected.has_value() || info.expanded.has_value() || info.range.has_value())
                return false;
            // 눌러서 정렬하는 머리글 칸도 실행이다 (`access_info::sort`). 정렬은 앱이 다시 그려 알리는 결과라 상태 패턴이 없다.
            if (info.role == access_role::header_item)
                return info.sort.has_value();
            return info.role == access_role::button || info.role == access_role::link || info.role == access_role::menu_item;
        }

        // UIA HeadingLevel 값이다. 제목이 아니면 HeadingLevel_None이다. 아홉 수준의 값은 잇달아 있다.
        [[nodiscard]] long heading_level_of(const access_info& info) noexcept
        {
            return HeadingLevel_None + access_heading_level(info);
        }

        // 머리글 칸의 정렬 상태 글이다 (UIA ItemStatus). 정렬하지 않았거나 정렬할 수 없으면 비어 있다.
        [[nodiscard]] std::u8string_view sort_status_of(const access_info& info) noexcept
        {
            if (info.sort == access_sort::ascending)
                return default_text::table_sorted_ascending();
            if (info.sort == access_sort::descending)
                return default_text::table_sorted_descending();
            return {};
        }

        // 키로 한 자리씩 옮길 수 있는 항목이 지금 듣는 키다. 없으면 비어 있다.
        //  - **실제로 듣는 키만 적는다.** `move`는 `reorder_keys`를 꺼도 남으므로 키 처리기(`key_reorder`)가 섰는지 함께 본다.
        //  - UIA는 조합이 둘일 때의 적는 법을 정하지 않는다. ARIA `aria-keyshortcuts`처럼 빈칸으로 가른다. 브라우저가 이 속성에
        //    그대로 옮기는 꼴이다.
        [[nodiscard]] std::u8string move_keys_of(const ui_element& element, const access_info& info)
        {
            if (info.move.has_value() == false || element.enabled() == false || element.key_reorder() == nullptr)
                return {};
            const bool horizontal { element.key_reorder()->axis == focus_axis::horizontal };
            std::u8string keys {};
            const auto append = [&keys](const key_code key) {
                if (keys.empty() == false)
                    keys += u8' ';
                keys += shortcut_label({ .key = key, .control = true, .shift = true });
            };
            if (info.move->previous)
                append(horizontal ? key_code::arrow_left : key_code::arrow_up);
            if (info.move->next)
                append(horizontal ? key_code::arrow_right : key_code::arrow_down);
            return keys;
        }

        // ARIA의 정렬 낱말이다 (UIA AriaProperties의 `sort=`). 언어와 무관한 기계 어휘라 자동화 script가 읽는다.
        [[nodiscard]] std::u8string_view aria_sort_of(const access_info& info) noexcept
        {
            if (info.sort.has_value() == false)
                return {};
            switch (*info.sort)
            {
            case access_sort::ascending:
                return u8"sort=ascending";
            case access_sort::descending:
                return u8"sort=descending";
            case access_sort::none:
                break;
            }
            return u8"sort=none";
        }

        [[nodiscard]] BSTR bstr_from_utf8(const std::u8string_view text)
        {
            const utf_conversion_result<std::wstring> converted { utf8_to_utf16(text) };
            if (converted.value.has_value() == false)
                return SysAllocString(L"");
            return SysAllocStringLen(converted.value->data(), static_cast<UINT>(converted.value->size()));
        }

        void set_bool(VARIANT& variant, const bool value) noexcept
        {
            variant.vt = VT_BOOL;
            variant.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
        }

        void set_int(VARIANT& variant, const long value) noexcept
        {
            variant.vt = VT_I4;
            variant.lVal = value;
        }

        // 뒤를 가둔 대화상자다 (modal dialog, modal 시트, 덮개 풍선). 가두지 않는 대화상자는 modal이 아니고, 가두기만
        // 하는 것(표의 칸 편집기)은 대화상자가 아니다.
        [[nodiscard]] bool modal_dialog(const ui_element& element)
        {
            return element.focus_trap() && element.accessibility().role == access_role::dialog;
        }

        // kind:owner — 자동화 script가 요소를 집는 손잡이다 (AutomationId).
        [[nodiscard]] std::wstring automation_id_of(const ui_element_id& id)
        {
            std::wstring identifier { std::to_wstring(static_cast<std::uint32_t>(id.kind)) };
            identifier.push_back(L':');
            if (const utf_conversion_result<std::wstring> owner { utf8_to_utf16(id.owner) }; owner.value.has_value())
                identifier.append(*owner.value);
            return identifier;
        }

        // `automation_id_of`의 역이다. 모양이 맞지 않으면 nullopt다.
        [[nodiscard]] std::optional<ui_element_id> id_from_automation_id(const std::wstring_view identifier)
        {
            const std::size_t colon { identifier.find(L':') };
            if (colon == std::wstring_view::npos || colon == 0u)
                return std::nullopt;
            std::uint32_t kind { 0 };
            for (const wchar_t digit : identifier.substr(0, colon))
            {
                if (digit < L'0' || digit > L'9')
                    return std::nullopt;
                kind = kind * 10u + static_cast<std::uint32_t>(digit - L'0');
            }
            const utf_conversion_result<std::u8string> owner { utf16_to_utf8(identifier.substr(colon + 1u)) };
            if (owner.value.has_value() == false)
                return std::nullopt;
            return ui_element_id { static_cast<ui_element_kind>(kind), std::move(*owner.value) };
        }

        // 텍스트 칸의 표시 문서다 — 확정 글, 조합 중에는 조합 글 (caret은 그
        // 문서 기준, 조합 중의 선택은 caret 하나다 — IME가 문서를 소유한다).
        // TSF가 같은 원천(요소의 발행본)에서 같은 문서를 본다.
        struct access_text_document
        {
            std::u8string_view text {};
            std::size_t caret { 0 };
            std::size_t anchor { 0 };
            bool composing { false };
            // 칸이 그리는 구간이다 (확정 글 기준). 조합 중에는 문서가 조합 글이라 offset이 맞지 않아 싣지 않는다.
            const std::vector<text_span>* spans { nullptr };
        };

        // 암호 칸은 문서를 내주지 않는다 — Text pattern 없이 가린 값(Value)과 IsPassword만 알린다.
        [[nodiscard]] std::optional<access_text_document> text_document_of(const ui_element& element)
        {
            const std::optional<text_input_snapshot> snapshot { element.text_input() };
            if (snapshot.has_value() == false || snapshot->secret)
                return std::nullopt;
            if (snapshot->composing)
                return access_text_document { snapshot->composition_text, snapshot->composition_caret, snapshot->composition_caret, true };
            return access_text_document { snapshot->text, snapshot->caret, snapshot->anchor, false, snapshot->spans };
        }

        // 보조 기술에 알리는 서식 속성이다 (docs/rich-edit-design.md 결정 6). 그린 대로 답해 서식 칸과 구문 강조 칸을
        // 가르지 않는다. 코드는 알리지 않는다 (provider가 글꼴 이름을 모른다).
        enum class access_text_attribute
        {
            weight,
            italic,
            underline,
        };

        [[nodiscard]] std::optional<access_text_attribute> text_attribute_of(const TEXTATTRIBUTEID attribute) noexcept
        {
            if (attribute == UIA_FontWeightAttributeId)
                return access_text_attribute::weight;
            if (attribute == UIA_IsItalicAttributeId)
                return access_text_attribute::italic;
            if (attribute == UIA_UnderlineStyleAttributeId)
                return access_text_attribute::underline;
            return std::nullopt;
        }

        [[nodiscard]] bool span_has(const text_span& span, const access_text_attribute attribute) noexcept
        {
            switch (attribute)
            {
            case access_text_attribute::weight:
                return span.bold;
            case access_text_attribute::italic:
                return span.italic;
            case access_text_attribute::underline:
                return span.underline;
            }
            return false;
        }

        // 굵게 700, 보통 400이다 (UIA FontWeight의 값). 밑줄은 한 줄과 없음 둘이다.
        constexpr long bold_font_weight { 700 };
        constexpr long normal_font_weight { 400 };

        [[nodiscard]] VARIANT attribute_variant(const access_text_attribute attribute, const bool on) noexcept
        {
            VARIANT value {};
            switch (attribute)
            {
            case access_text_attribute::weight:
                value.vt = VT_I4;
                value.lVal = on ? bold_font_weight : normal_font_weight;
                break;
            case access_text_attribute::italic:
                value.vt = VT_BOOL;
                value.boolVal = on ? VARIANT_TRUE : VARIANT_FALSE;
                break;
            case access_text_attribute::underline:
                value.vt = VT_I4;
                value.lVal = on ? TextDecorationLineStyle_Single : TextDecorationLineStyle_None;
                break;
            }
            return value;
        }

        // 보조 기술이 찾는 값이 켜짐인지 꺼짐인지다. 이 provider가 답하는 값이 아니면 없다 (아무 범위도 맞지 않는다).
        [[nodiscard]] std::optional<bool> wanted_attribute(const access_text_attribute attribute, const VARIANT& value) noexcept
        {
            switch (attribute)
            {
            case access_text_attribute::weight:
                if (value.vt != VT_I4 || (value.lVal != bold_font_weight && value.lVal != normal_font_weight))
                    return std::nullopt;
                return value.lVal == bold_font_weight;
            case access_text_attribute::italic:
                if (value.vt != VT_BOOL)
                    return std::nullopt;
                return value.boolVal != VARIANT_FALSE;
            case access_text_attribute::underline:
                if (value.vt != VT_I4 || (value.lVal != TextDecorationLineStyle_Single && value.lVal != TextDecorationLineStyle_None))
                    return std::nullopt;
                return value.lVal == TextDecorationLineStyle_Single;
            }
            return std::nullopt;
        }

        struct attribute_piece
        {
            std::size_t begin { 0 };
            std::size_t end { 0 };
            bool on { false };
        };

        // [begin, end)를 그 속성의 값이 같은 조각으로 나눈다 (begin 순, 맞닿은 같은 값은 합친다). 구간 밖의 글자는 꺼짐이다.
        [[nodiscard]] std::vector<attribute_piece> attribute_pieces(const std::vector<text_span>* const spans, const access_text_attribute attribute, const std::size_t begin, const std::size_t end)
        {
            std::vector<attribute_piece> pieces {};
            std::size_t cursor { begin };
            const auto push = [&pieces, &cursor](const std::size_t to, const bool on) {
                if (to <= cursor)
                    return;
                if (pieces.empty() == false && pieces.back().on == on)
                    pieces.back().end = to;
                else
                    pieces.push_back({ cursor, to, on });
                cursor = to;
            };
            if (spans != nullptr)
                for (const text_span& span : text_spans_in_range(*spans, begin, end))
                {
                    push(std::max(span.begin, begin), false);
                    push(std::min(span.end, end), span_has(span, attribute));
                }
            push(end, false);
            return pieces;
        }

        // UTF-8 문자 경계 걷기다 (경계 밖 offset은 끝으로 잘려 들어온다).
        [[nodiscard]] std::size_t step_character_forward(const std::u8string_view text, const std::size_t offset) noexcept
        {
            if (offset >= text.size())
                return text.size();
            return offset + text::utf8_decode(text, offset).length;
        }

        [[nodiscard]] std::size_t step_character_backward(const std::u8string_view text, const std::size_t offset) noexcept
        {
            if (offset == 0)
                return 0;
            std::size_t previous { offset - 1 };
            // continuation byte(0b10xxxxxx)를 지나 문자 시작까지 되돌아간다.
            while (previous > 0 && (static_cast<unsigned char>(text[previous]) & 0xC0u) == 0x80u)
                --previous;
            return previous;
        }

        // COM 경계다 — C++ 예외는 지원되는 오류 전달 수단이 아니라 HRESULT로
        // 바꾼다 (`deliver_file_drop`이 WndProc 경계에서 하는 것과 같은 불변식).
        // 할당·vector·string·SafeArray를 만지는 진입점과 요소를 찾는 진입점의 본문이 이 안을 지난다.
        //  - 메모리 부족은 답이 말한다. 그 밖은 앱의 코드가 던진 것이라 까닭을 알도록 진단을 남긴다. 글이 상수이고 담을 것이
        //    없어, 어느 thread에서 불려도 다시 던지지 않는다.
        //  - 명령(누르기·값 바꾸기·들이기)은 `action_failure`를 넘긴다.
        constexpr const wchar_t* query_failure { L"The accessibility query threw an exception." };
        constexpr const wchar_t* action_failure { L"The accessibility action threw an exception." };

        template<typename callable_type>
        [[nodiscard]] HRESULT guarded(const wchar_t* const failure, callable_type&& body) noexcept
        {
            try
            {
                return body();
            }
            catch (const std::bad_alloc&)
            {
                return E_OUTOFMEMORY;
            }
            catch (...)
            {
                OutputDebugStringW(failure);
                OutputDebugStringW(L"\n");
                return E_FAIL;
            }
        }

        template<typename callable_type>
        [[nodiscard]] HRESULT guarded(callable_type&& body) noexcept
        {
            return guarded(query_failure, std::forward<callable_type>(body));
        }
    }

    namespace {
        using raise_notification = HRESULT(WINAPI*)(IRawElementProviderSimple*, NotificationKind, NotificationProcessing, BSTR, BSTR);

        [[nodiscard]] raise_notification find_raise_notification() noexcept
        {
            const HMODULE module { GetModuleHandleW(L"uiautomationcore.dll") };
            return module != nullptr ? reinterpret_cast<raise_notification>(GetProcAddress(module, "UiaRaiseNotificationEvent")) : nullptr;
        }

        // 기본 이벤트 창구다 — OS로 그대로 쏜다.
        // 상태가 없어 프로세스 공용 하나로 충분하다.
        // 클라이언트가 없으면 아무것도 쏘지 않는다 — `UiaRaise*`도 스스로
        // 거르지만, 이 관문이 있어야 창 없는 test 실행이 UIA core를 아예
        // 건드리지 않는다.
        class live_uia_event_sink final : public uia_event_sink
        {
        public:
            void focus_changed(uia_element_provider& provider) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                static_cast<void>(UiaRaiseAutomationEvent(&provider, UIA_AutomationFocusChangedEventId));
            }

            void invoked(uia_element_provider& provider) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                static_cast<void>(UiaRaiseAutomationEvent(&provider, UIA_Invoke_InvokedEventId));
            }

            void property_changed(uia_element_provider& provider, const PROPERTYID property, const VARIANT& old_value, const VARIANT& new_value) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                static_cast<void>(UiaRaiseAutomationPropertyChangedEvent(&provider, property, old_value, new_value));
            }

            void element_selected(uia_element_provider& provider) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                static_cast<void>(UiaRaiseAutomationEvent(&provider, UIA_SelectionItem_ElementSelectedEventId));
            }

            void element_added_to_selection(uia_element_provider& provider) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                static_cast<void>(UiaRaiseAutomationEvent(&provider, UIA_SelectionItem_ElementAddedToSelectionEventId));
            }

            void element_removed_from_selection(uia_element_provider& provider) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                static_cast<void>(UiaRaiseAutomationEvent(&provider, UIA_SelectionItem_ElementRemovedFromSelectionEventId));
            }

            void selection_invalidated(uia_element_provider& provider) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                static_cast<void>(UiaRaiseAutomationEvent(&provider, UIA_Selection_InvalidatedEventId));
            }

            void structure_changed(IRawElementProviderSimple& provider) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                // 무엇이 들고 났는지까지 세지 않는다 — 자식 구성이 바뀌었으니
                // 다시 읽으라는 알림이 이 저장소 규모의 정직한 최소다.
                static_cast<void>(UiaRaiseStructureChangedEvent(&provider, StructureChangeType_ChildrenInvalidated, nullptr, 0));
            }

            void notification(uia_element_provider& provider, const std::u8string_view text) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                // Windows 10 1709부터 있는 함수라 실행 중에 찾는다. 없으면 속성 변화만 알린다.
                static const raise_notification raise { find_raise_notification() };
                if (raise == nullptr)
                    return;
                BSTR display { bstr_from_utf8(text) };
                BSTR activity { SysAllocString(L"luil.input-error") };
                static_cast<void>(raise(&provider, NotificationKind_Other, NotificationProcessing_ImportantMostRecent, display, activity));
                SysFreeString(activity);
                SysFreeString(display);
            }

            void live_region_changed(uia_element_provider& provider) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                static_cast<void>(UiaRaiseAutomationEvent(&provider, UIA_LiveRegionChangedEventId));
            }

            void text_changed(uia_element_provider& provider) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                static_cast<void>(UiaRaiseAutomationEvent(&provider, UIA_Text_TextChangedEventId));
            }

            void text_selection_changed(uia_element_provider& provider) override
            {
                if (UiaClientsAreListening() == FALSE)
                    return;
                static_cast<void>(UiaRaiseAutomationEvent(&provider, UIA_Text_TextSelectionChangedEventId));
            }
        };

        [[nodiscard]] uia_event_sink& default_event_sink() noexcept
        {
            static live_uia_event_sink sink {};
            return sink;
        }
    }

    std::optional<rect_f> uia_surface_host::accessibility_client_bounds(rect_f bounds) const noexcept
    {
        bounds.y -= static_cast<float>(accessibility_content_offset_y());
        if (const std::optional<rect_f> viewport { accessibility_viewport() }; viewport.has_value())
        {
            const float left { std::max(bounds.x, viewport->x) };
            const float top { std::max(bounds.y, viewport->y) };
            const float right { std::min(bounds.x + bounds.width, viewport->x + viewport->width) };
            const float bottom { std::min(bounds.y + bounds.height, viewport->y + viewport->height) };
            if (right < left || bottom <= top)
                return std::nullopt;
            bounds = { left, top, right - left, bottom - top };
        }
        return bounds;
    }

    ui_element_id take_focus_announcement(ui_element_id& announced, const ui_element_id& focused, const bool lent)
    {
        if (lent)
        {
            announced = {};
            return {};
        }
        if (focused == announced)
            return {};
        announced = focused;
        return focused;
    }

    // --- uia_root_provider ---

    uia_root_provider::uia_root_provider(uia_surface_host& host) noexcept
        : host_ { &host }
        , events_ { &default_event_sink() }
    {
    }

    void uia_root_provider::detach() noexcept
    {
        host_ = nullptr;
    }

    uia_surface_host* uia_root_provider::host() const noexcept
    {
        return host_;
    }

    uia_element_provider* uia_root_provider::make_element_provider(ui_element_id id, ui_element_id container)
    {
        return new uia_element_provider { *this, std::move(id), std::move(container) };
    }

    void uia_root_provider::announce_focus(const ui_element_id& id)
    {
        uia_element_provider* const provider { make_element_provider(id) };
        events_->focus_changed(*provider);
        provider->Release();
    }

    std::optional<uia_root_provider::seen_text> uia_root_provider::observe_text(const ui_element_id& focused) const
    {
        const ui_tree* const tree { host_ != nullptr ? host_->accessibility_tree() : nullptr };
        if (tree == nullptr || tree->access_contains(focused) == false)
            return std::nullopt;
        const ui_element* const element { tree->find(focused) };
        // Text pattern을 내거는 자리와 같은 술어다 (`GetPatternProvider`).
        if (element == nullptr || element->accessibility().role != access_role::edit)
            return std::nullopt;
        const std::optional<access_text_document> document { text_document_of(*element) };
        if (document.has_value() == false)
            return std::nullopt;
        return seen_text { document->text, document->caret, document->anchor };
    }

    void uia_root_provider::seed_text(const ui_element_id& focused)
    {
        if (observed_text_.has_value())
            return;
        if (const std::optional<seen_text> seen { observe_text(focused) }; seen.has_value())
            observed_text_ = observed_text { focused, std::u8string { seen->text }, seen->caret, seen->anchor };
    }

    void uia_root_provider::announce_text(const ui_element_id& focused)
    {
        const std::optional<seen_text> seen { observe_text(focused) };
        if (seen.has_value() == false)
        {
            observed_text_.reset();
            return;
        }
        // 그릴 때마다 오는 길이라 긴 글은 바뀐 때에만 복사한다.
        const bool same_box { observed_text_.has_value() && observed_text_->id == focused };
        const bool rewritten { same_box && observed_text_->text != seen->text };
        const bool moved { same_box && (observed_text_->caret != seen->caret || observed_text_->anchor != seen->anchor) };
        if (same_box && rewritten == false && moved == false)
            return;
        observed_text_ = observed_text { focused, std::u8string { seen->text }, seen->caret, seen->anchor };
        if (same_box == false)
            return;
        uia_element_provider* const provider { make_element_provider(focused) };
        if (rewritten)
            events_->text_changed(*provider);
        events_->text_selection_changed(*provider);
        provider->Release();
    }

    namespace {
        [[nodiscard]] VARIANT variant_from_utf8(const std::u8string_view text)
        {
            VARIANT value {};
            value.vt = VT_BSTR;
            value.bstrVal = bstr_from_utf8(text);
            return value;
        }

        [[nodiscard]] VARIANT variant_from_bool(const bool value) noexcept
        {
            VARIANT variant {};
            set_bool(variant, value);
            return variant;
        }

        [[nodiscard]] VARIANT variant_from_int(const long number) noexcept
        {
            VARIANT value {};
            value.vt = VT_I4;
            value.lVal = number;
            return value;
        }

        [[nodiscard]] VARIANT variant_from_double(const double number) noexcept
        {
            VARIANT value {};
            value.vt = VT_R8;
            value.dblVal = number;
            return value;
        }

        // 범위 값(float)을 UIA의 double로 옮긴다. static_cast는 float의 이진 오차를 그대로 실어
        // 평균 별점 4.3이 4.30000019로 읽힌다. float를 되읽을 수 있는 가장 짧은 십진 표기로 적고
        // 그 글을 double로 읽어, 앱이 쓴 값 그대로 보조 기술에 나간다.
        [[nodiscard]] double range_number(const float value) noexcept
        {
            if (std::isfinite(value) == false)
                return static_cast<double>(value);
            std::array<char, 48> text {};
            const std::to_chars_result written { std::to_chars(text.data(), text.data() + text.size(), value) };
            if (written.ec != std::errc {})
                return static_cast<double>(value);
            double number { 0.0 };
            const std::from_chars_result read { std::from_chars(text.data(), written.ptr, number) };
            if (read.ec != std::errc {})
                return static_cast<double>(value);
            return number;
        }

        // UIA LiveSetting 값이다.
        [[nodiscard]] long live_setting_of(const access_live live) noexcept
        {
            switch (live)
            {
            case access_live::polite:
                return Polite;
            case access_live::assertive:
                return Assertive;
            default:
                return Off;
            }
        }

        // 보조 기술이 HelpText로 읽는 글이다. 입력 칸의 오류 글이 있으면 그것이 먼저다 — 사용자가 지금 들어야 하는 것이
        // 그 글이다. 없으면 도움말(`access_info::help`, 기본은 tooltip 글)이다.
        [[nodiscard]] std::u8string_view help_text_of(const access_info& info) noexcept
        {
            return info.error.empty() ? std::u8string_view { info.help } : std::u8string_view { info.error };
        }

        // property 짝 하나를 이벤트 하나로 쏘고 VARIANT를 정리한다.
        void raise_property(uia_event_sink& events, uia_element_provider& provider, const PROPERTYID property, VARIANT old_value, VARIANT new_value)
        {
            events.property_changed(provider, property, old_value, new_value);
            static_cast<void>(VariantClear(&old_value));
            static_cast<void>(VariantClear(&new_value));
        }
    }

    void uia_root_provider::announce_changes(const std::vector<access_change>& changes)
    {
        for (const access_change& change : changes)
        {
            if (change.kind == access_change_kind::structure)
            {
                // 빈 id는 표면 root 바로 아래가 바뀌었다는 뜻이다.
                if (change.id == ui_element_id {})
                {
                    events_->structure_changed(*this);
                    continue;
                }
                uia_element_provider* const provider { make_element_provider(change.id) };
                events_->structure_changed(*provider);
                provider->Release();
                continue;
            }

            uia_element_provider* const provider { make_element_provider(change.id) };
            if (change.kind == access_change_kind::live_region)
            {
                events_->live_region_changed(*provider);
                provider->Release();
                continue;
            }
            if (change.kind == access_change_kind::selected)
            {
                events_->element_selected(*provider);
                provider->Release();
                continue;
            }
            // 다중 선택의 변화다 — 더하기·빼기는 항목, 한꺼번의 변화는 container가 쏜다.
            if (change.kind == access_change_kind::added_to_selection || change.kind == access_change_kind::removed_from_selection || change.kind == access_change_kind::selection_invalidated)
            {
                if (change.kind == access_change_kind::added_to_selection)
                    events_->element_added_to_selection(*provider);
                else if (change.kind == access_change_kind::removed_from_selection)
                    events_->element_removed_from_selection(*provider);
                else
                    events_->selection_invalidated(*provider);
                provider->Release();
                continue;
            }

            // property 하나의 짝에서 바뀐 낱말들을 편다 — 낱말마다 이벤트 하나다.
            const access_info& before { change.previous };
            const access_info& after { change.current };
            if (before.name != after.name)
                raise_property(*events_, *provider, UIA_NamePropertyId, variant_from_utf8(before.name), variant_from_utf8(after.name));
            if (before.value != after.value)
                raise_property(*events_, *provider, UIA_ValueValuePropertyId, variant_from_utf8(before.value), variant_from_utf8(after.value));
            if (before.checked != after.checked || before.mixed != after.mixed)
                raise_property(*events_, *provider, UIA_ToggleToggleStatePropertyId, variant_from_int(toggle_state_of(before)), variant_from_int(toggle_state_of(after)));
            if (before.expanded != after.expanded)
            {
                const auto state { [](const std::optional<bool>& expanded) { return expanded == true ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed; } };
                raise_property(*events_, *provider, UIA_ExpandCollapseExpandCollapseStatePropertyId, variant_from_int(state(before.expanded)), variant_from_int(state(after.expanded)));
            }
            // 범위는 값의 변화만 알린다 — 경계(minimum·maximum)가 흔들리는
            // frame은 구조가 아니라 표시의 사정이고, 보조 기술이 듣는 것은 값이다.
            // 오류는 상태와 글을 함께 알린다. Narrator는 속성 변화만으로는 오류를 읽지 않으므로, 새로 생기거나 바뀐
            // 오류 글은 알림으로 읽게 한다 (number-input-design.md).
            if (before.invalid != after.invalid)
                raise_property(*events_, *provider, UIA_IsDataValidForFormPropertyId, variant_from_bool(before.invalid == false), variant_from_bool(after.invalid == false));
            // 도움말은 보조 기술이 읽는 글(오류 글이 먼저다)이 바뀐 때 알린다. 비활성 단추가 까닭을 바꾸는 것도 이 길이다.
            if (help_text_of(before) != help_text_of(after))
                raise_property(*events_, *provider, UIA_HelpTextPropertyId, variant_from_utf8(help_text_of(before)), variant_from_utf8(help_text_of(after)));
            if (before.error != after.error && after.error.empty() == false && after.mirrors_error == false)
                events_->notification(*provider, after.error);
            // 활성이 바뀌면 알린다. 비활성 단추는 tree에 남으므로 "이제 누를 수 있다"는 이 알림으로만 들린다.
            if (before.enabled != after.enabled)
                raise_property(*events_, *provider, UIA_IsEnabledPropertyId, variant_from_bool(before.enabled), variant_from_bool(after.enabled));
            if (before.live != after.live)
                raise_property(*events_, *provider, UIA_LiveSettingPropertyId, variant_from_int(live_setting_of(before.live)), variant_from_int(live_setting_of(after.live)));
            if (heading_level_of(before) != heading_level_of(after))
                raise_property(*events_, *provider, UIA_HeadingLevelPropertyId, variant_from_int(heading_level_of(before)), variant_from_int(heading_level_of(after)));
            // 흘림 자리는 자리(백분율)가 바뀐 축만 알린다 (범위 값과 같은 까닭으로 보이는 몫은 알리지 않는다).
            if (before.scroll.has_value() && after.scroll.has_value())
            {
                if (before.scroll->vertical_percent != after.scroll->vertical_percent)
                    raise_property(*events_, *provider, UIA_ScrollVerticalScrollPercentPropertyId, variant_from_double(static_cast<double>(before.scroll->vertical_percent)),
                        variant_from_double(static_cast<double>(after.scroll->vertical_percent)));
                if (before.scroll->horizontal_percent != after.scroll->horizontal_percent)
                    raise_property(*events_, *provider, UIA_ScrollHorizontalScrollPercentPropertyId, variant_from_double(static_cast<double>(before.scroll->horizontal_percent)),
                        variant_from_double(static_cast<double>(after.scroll->horizontal_percent)));
            }
            // 정렬 방향이 바뀐 머리글 칸은 상태 글의 변화를 알린다. 표가 다시 그려 방향이 바뀐 것을 보조 기술이 듣는 길이다.
            if (sort_status_of(before) != sort_status_of(after))
                raise_property(*events_, *provider, UIA_ItemStatusPropertyId, variant_from_utf8(sort_status_of(before)), variant_from_utf8(sort_status_of(after)));
            if (before.range.has_value() && after.range.has_value() && before.range->value != after.range->value)
                raise_property(*events_, *provider, UIA_RangeValueValuePropertyId, variant_from_double(range_number(before.range->value)), variant_from_double(range_number(after.range->value)));
            provider->Release();
        }
    }

    void uia_root_provider::set_event_sink_for_test(uia_event_sink& sink) noexcept
    {
        events_ = &sink;
    }

    void uia_root_provider::announce_invoked(uia_element_provider& provider)
    {
        events_->invoked(provider);
    }

    HRESULT uia_root_provider::QueryInterface(REFIID riid, void** object)
    {
        if (object == nullptr)
            return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(IRawElementProviderSimple))
            *object = static_cast<IRawElementProviderSimple*>(this);
        else if (riid == __uuidof(IRawElementProviderFragment))
            *object = static_cast<IRawElementProviderFragment*>(this);
        else if (riid == __uuidof(IRawElementProviderFragmentRoot))
            *object = static_cast<IRawElementProviderFragmentRoot*>(this);
        else if (riid == __uuidof(IRawElementProviderHwndOverride))
            *object = static_cast<IRawElementProviderHwndOverride*>(this);
        else
        {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    ui_element_id uia_root_provider::embedding_element(const HWND window) const
    {
        const ui_tree* const tree { host_ != nullptr ? host_->accessibility_tree() : nullptr };
        if (tree == nullptr || window == nullptr)
            return {};
        // 표면이 답하고 tree가 확인한다. 지금 tree에 없는 요소는 대신 설 수 없다 (그 창은 기본 provider대로 선다).
        const ui_element_id element { host_->accessibility_window_element(window) };
        const ui_element* const found { element != ui_element_id {} && tree->access_contains(element) ? tree->find(element) : nullptr };
        if (found == nullptr || host_->accessibility_embedded_window(*found) != window)
            return {};
        return element;
    }

    bool uia_root_provider::covered_window(const HWND window) const
    {
        const ui_tree* const tree { host_ != nullptr ? host_->accessibility_tree() : nullptr };
        if (tree == nullptr || window == nullptr)
            return false;
        const ui_element_id element { host_->accessibility_window_element(window) };
        const ui_element* const found { element != ui_element_id {} ? tree->find(element) : nullptr };
        return found != nullptr && tree->access_contains(element) == false && host_->accessibility_embedded_window(*found) == window;
    }

    HRESULT uia_root_provider::GetOverrideProviderForHwnd(const HWND window, IRawElementProviderSimple** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            if (host_ == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 대신하는 요소가 없으면 그 창은 기본 provider대로 선다.
            //  - 대신하는 것은 **요소 자신**이다 (WinUI의 WebView2가 같은 자리에서 컨트롤 자신의 provider를 낸다).
            //    따로 감싼 자식을 내세우면 그 자식이 우리 fragment tree에 속하는지 그 창에 속하는지가 갈려,
            //    UIA가 그 창에서 나오는 길(형제 찾기)을 끝없이 돈다.
            const ui_element_id element { embedding_element(window) };
            if (element == ui_element_id {})
            {
                if (covered_window(window))
                    *result = static_cast<IRawElementProviderSimple*>(new uia_covered_window_provider { *this, window });
                return S_OK;
            }
            *result = static_cast<IRawElementProviderSimple*>(make_element_provider(element));
            return S_OK;
        });
    }

    ULONG uia_root_provider::AddRef()
    {
        return ++references_;
    }

    ULONG uia_root_provider::Release()
    {
        const ULONG remaining { --references_ };
        if (remaining == 0)
            delete this;
        return remaining;
    }

    HRESULT uia_root_provider::get_ProviderOptions(ProviderOptions* options)
    {
        if (options == nullptr)
            return E_POINTER;
        // 모든 호출을 창 thread(STA)로 모은다 — 표면 상태의 "UI thread 전용"
        // 계약이 새 동기화 없이 지켜진다 (accessibility-design.md).
        *options = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }

    HRESULT uia_root_provider::GetPatternProvider(const PATTERNID pattern, IUnknown** result)
    {
        static_cast<void>(pattern);
        if (result == nullptr)
            return E_POINTER;
        *result = nullptr;
        return S_OK;
    }

    HRESULT uia_root_provider::GetPropertyValue(const PROPERTYID property, VARIANT* result)
    {
        static_cast<void>(property);
        if (result == nullptr)
            return E_POINTER;
        // 창 수준 속성(이름·자리)은 host 창(HWND) provider가 답한다.
        result->vt = VT_EMPTY;
        return host_ != nullptr ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
    }

    HRESULT uia_root_provider::get_HostRawElementProvider(IRawElementProviderSimple** result)
    {
        if (result == nullptr)
            return E_POINTER;
        *result = nullptr;
        if (host_ == nullptr)
            return UIA_E_ELEMENTNOTAVAILABLE;
        const HWND window { host_->accessibility_window() };
        if (window == nullptr)
            return S_OK;
        return UiaHostProviderFromHwnd(window, result);
    }

    HRESULT uia_root_provider::Navigate(const NavigateDirection direction, IRawElementProviderFragment** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            if (host_ == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            if (direction != NavigateDirection_FirstChild && direction != NavigateDirection_LastChild)
                return S_OK;
            const ui_tree* const tree { host_->accessibility_tree() };
            if (tree == nullptr)
                return S_OK;
            // tree root가 구조(`none`)면 접혀 그 자식이 최상위가 된다 — 접근
            // tree의 통상 규칙 그대로다. 빈 tree(null root)면 자식도 없다.
            const std::vector<const ui_element*>& children { tree->access_top_level() };
            if (children.empty())
                return S_OK;
            const ui_element* const child { direction == NavigateDirection_FirstChild ? children.front() : children.back() };
            *result = make_element_provider(child->id());
            return S_OK;
        });
    }

    HRESULT uia_root_provider::GetRuntimeId(SAFEARRAY** result)
    {
        if (result == nullptr)
            return E_POINTER;
        // 창의 id는 host(HWND)가 정한다.
        *result = nullptr;
        return S_OK;
    }

    HRESULT uia_root_provider::get_BoundingRectangle(UiaRect* result)
    {
        if (result == nullptr)
            return E_POINTER;
        // 창의 자리도 host가 정한다.
        *result = {};
        return S_OK;
    }

    HRESULT uia_root_provider::GetEmbeddedFragmentRoots(SAFEARRAY** result)
    {
        if (result == nullptr)
            return E_POINTER;
        *result = nullptr;
        return S_OK;
    }

    HRESULT uia_root_provider::SetFocus()
    {
        // 창 초점은 OS의 것이다.
        return S_OK;
    }

    HRESULT uia_root_provider::get_FragmentRoot(IRawElementProviderFragmentRoot** result)
    {
        if (result == nullptr)
            return E_POINTER;
        AddRef();
        *result = this;
        return S_OK;
    }

    HRESULT uia_root_provider::ElementProviderFromPoint(const double x, const double y, IRawElementProviderFragment** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            if (host_ == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const ui_tree* const tree { host_->accessibility_tree() };
            const HWND window { host_->accessibility_window() };
            if (tree == nullptr)
                return S_OK;
            POINT point { static_cast<LONG>(std::lround(x)), static_cast<LONG>(std::lround(y)) };
            if (window != nullptr && ScreenToClient(window, &point) == FALSE)
                return S_OK;
            if (const std::optional<rect_f> viewport { host_->accessibility_viewport() };
                viewport.has_value() && viewport->contains(static_cast<float>(point.x), static_cast<float>(point.y)) == false)
                return S_OK;
            const ui_element* const element { access_element_at(*tree, static_cast<float>(point.x), static_cast<float>(point.y + host_->accessibility_content_offset_y())) };
            if (element == nullptr)
                return S_OK;
            *result = make_element_provider(element->id());
            return S_OK;
        });
    }

    HRESULT uia_root_provider::GetFocus(IRawElementProviderFragment** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            if (host_ == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 표면이 알릴 초점을 답한다. popup의 초점과 메뉴 강조는 OS focus로는 보이지 않는다
            // (accessibility-design.md).
            const ui_element_id focused { host_->accessibility_focus() };
            if (focused == ui_element_id {})
                return S_OK;
            const ui_tree* const tree { host_->accessibility_tree() };
            if (tree == nullptr || tree->access_contains(focused) == false)
                return S_OK;
            *result = make_element_provider(focused);
            return S_OK;
        });
    }

    namespace {
        struct grid_position
        {
            const table_element* table {};
            std::size_t row {};
            std::size_t column {};
        };

        // 가상 목록의 본문만 DataGrid다. 같은 owner로 실제 표를 찾고 행과 열을 현재 순서에 대입한다.
        [[nodiscard]] grid_position grid_at(const ui_tree* const tree, const ui_element_id& id, const ui_element_id& container = {})
        {
            const bool cell { id.kind == ui_element_kind::table_cell };
            const auto& grid { cell ? container : id };
            if (tree == nullptr || grid.kind != ui_element_kind::virtual_list || tree->access_contains(grid) == false)
                return {};
            const auto* const table { dynamic_cast<const table_element*>(tree->find({ ui_element_kind::table, grid.owner })) };
            if (table == nullptr || &table->body() != tree->find(grid) || table->body().access_leaf())
                return {};
            if (cell == false)
                return { table };
            const auto split { id.owner.rfind(u8'\u001f') };
            if (split == std::u8string::npos)
                return {};
            const auto row { table->body().access_item_index({ ui_element_kind::virtual_list_row, id.owner.substr(0, split) }) };
            if (row.has_value() == false)
                return {};
            const auto key { std::u8string_view { id.owner }.substr(split + 1u) };
            const auto& columns { table->config().columns };
            for (std::size_t column { 0 }; column < columns.size(); ++column)
                if (columns[column].key == key)
                    return { table, *row, column };
            return {};
        }
    }

    // --- uia_element_provider ---

    uia_covered_window_provider::uia_covered_window_provider(uia_root_provider& root, const HWND window) noexcept
        : root_ { &root }
        , window_ { window }
    {
        root_->AddRef();
    }

    uia_covered_window_provider::~uia_covered_window_provider()
    {
        root_->Release();
    }

    HRESULT uia_covered_window_provider::QueryInterface(REFIID riid, void** object)
    {
        if (object == nullptr)
            return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(IRawElementProviderSimple))
            *object = static_cast<IRawElementProviderSimple*>(this);
        else if (riid == __uuidof(IRawElementProviderFragment))
            *object = static_cast<IRawElementProviderFragment*>(this);
        else
        {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    ULONG uia_covered_window_provider::AddRef()
    {
        return ++references_;
    }

    ULONG uia_covered_window_provider::Release()
    {
        const ULONG remaining { --references_ };
        if (remaining == 0)
            delete this;
        return remaining;
    }

    HRESULT uia_covered_window_provider::get_ProviderOptions(ProviderOptions* options)
    {
        if (options == nullptr)
            return E_POINTER;
        *options = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading | ProviderOptions_OverrideProvider);
        return S_OK;
    }

    HRESULT uia_covered_window_provider::GetPatternProvider(const PATTERNID, IUnknown** result)
    {
        if (result == nullptr)
            return E_POINTER;
        *result = nullptr;
        return S_OK;
    }

    HRESULT uia_covered_window_provider::GetPropertyValue(const PROPERTYID property, VARIANT* result)
    {
        if (result == nullptr)
            return E_POINTER;
        result->vt = VT_EMPTY;
        if (property == UIA_IsControlElementPropertyId || property == UIA_IsContentElementPropertyId)
            set_bool(*result, false);
        else if (property == UIA_IsOffscreenPropertyId)
            set_bool(*result, true);
        return S_OK;
    }

    HRESULT uia_covered_window_provider::get_HostRawElementProvider(IRawElementProviderSimple** result)
    {
        if (result == nullptr)
            return E_POINTER;
        return UiaHostProviderFromHwnd(window_, result);
    }

    HRESULT uia_covered_window_provider::Navigate(const NavigateDirection direction, IRawElementProviderFragment** result)
    {
        if (result == nullptr)
            return E_POINTER;
        *result = nullptr;
        // 형제와 자식을 내지 않는다. 부모만 답해 여기 닿은 client가 창으로 나간다.
        if (direction == NavigateDirection_Parent)
        {
            root_->AddRef();
            *result = static_cast<IRawElementProviderFragment*>(root_);
        }
        return S_OK;
    }

    HRESULT uia_covered_window_provider::GetRuntimeId(SAFEARRAY** result)
    {
        if (result == nullptr)
            return E_POINTER;
        *result = nullptr;
        return S_OK;
    }

    HRESULT uia_covered_window_provider::get_BoundingRectangle(UiaRect* result)
    {
        if (result == nullptr)
            return E_POINTER;
        *result = UiaRect {};
        return S_OK;
    }

    HRESULT uia_covered_window_provider::GetEmbeddedFragmentRoots(SAFEARRAY** result)
    {
        if (result == nullptr)
            return E_POINTER;
        *result = nullptr;
        return S_OK;
    }

    HRESULT uia_covered_window_provider::SetFocus()
    {
        return UIA_E_INVALIDOPERATION;
    }

    HRESULT uia_covered_window_provider::get_FragmentRoot(IRawElementProviderFragmentRoot** result)
    {
        if (result == nullptr)
            return E_POINTER;
        root_->AddRef();
        *result = static_cast<IRawElementProviderFragmentRoot*>(root_);
        return S_OK;
    }

    uia_element_provider::uia_element_provider(uia_root_provider& root, ui_element_id id, ui_element_id container) noexcept
        : root_ { &root }
        , id_ { std::move(id) }
        , container_ { std::move(container) }
    {
        // root가 host를 들고 있어 요소보다 오래 살아야 한다.
        root_->AddRef();
    }

    uia_element_provider::~uia_element_provider()
    {
        root_->Release();
    }

    const ui_element_id& uia_element_provider::element_id() const noexcept
    {
        return id_;
    }

    const ui_element* uia_element_provider::resolve(const ui_tree** tree) const
    {
        const uia_surface_host* const host { root_->host() };
        if (host == nullptr)
            return nullptr;
        const ui_tree* const current { host->accessibility_tree() };
        if (current == nullptr)
            return nullptr;
        if (tree != nullptr)
            *tree = current;
        return current->access_contains(id_) ? current->find(id_) : nullptr;
    }

    const ui_element* uia_element_provider::resolve_item(const ui_tree** tree, std::unique_ptr<ui_element>& probe) const
    {
        const ui_tree* current { nullptr };
        if (const ui_element* const element { resolve(&current) }; element != nullptr || current == nullptr)
        {
            if (tree != nullptr)
                *tree = current;
            return element;
        }
        if (tree != nullptr)
            *tree = current;
        // 접근 tree에서 빠진 실제 자식을 가상 항목으로 되살리지 않는다.
        if (current->find(id_) != nullptr)
            return nullptr;
        if (id_.kind == ui_element_kind::table_cell)
        {
            const auto cell { grid_at(current, id_, container_) };
            if (cell.table == nullptr)
                return nullptr;
            // 선택과 활성 상태는 행의 것이다. 셀 참조가 행의 수명을 늘리지 않는다.
            probe = cell.table->body().access_item_probe(cell.row);
            return probe.get();
        }
        // 지어지지 않은 모델 항목이다. 숨은 container의 항목은 읽을 자리가 아니다 (`access_children`과 같은 답).
        if (container_ == ui_element_id {} || current->access_contains(container_) == false)
            return nullptr;
        const ui_element* const container { current->find(container_) };
        if (container == nullptr || container->access_leaf())
            return nullptr;
        const access_item_model* const items { container->access_items() };
        if (items == nullptr)
            return nullptr;
        const std::optional<std::size_t> index { items->access_item_index(id_) };
        if (index.has_value() == false)
            return nullptr;
        probe = items->access_item_probe(*index);
        return probe.get();
    }

    const ui_element* uia_element_provider::resolve_value(std::unique_ptr<ui_element>& probe) const
    {
        return id_.kind == ui_element_kind::table_cell ? resolve() : resolve_item(nullptr, probe);
    }

    const ui_element* uia_element_provider::item_container(const ui_tree& tree, std::size_t* index) const
    {
        if (id_.kind == ui_element_kind::table_cell)
        {
            const auto cell { grid_at(&tree, id_, container_) };
            if (cell.table == nullptr)
                return nullptr;
            if (index != nullptr)
                *index = cell.row;
            return &cell.table->body();
        }
        // 지어진 행은 감싼 선택 container가, 지어지지 않은 항목은 쥔 container가 모델이다.
        const ui_element* container { tree.find(id_) != nullptr ? access_item_container_of(tree, id_) : tree.find(container_) };
        const access_item_model* const items { container != nullptr ? container->access_items() : nullptr };
        if (items == nullptr)
            return nullptr;
        const std::optional<std::size_t> found { items->access_item_index(id_) };
        if (found.has_value() == false)
            return nullptr;
        if (index != nullptr)
            *index = *found;
        return container;
    }

    HRESULT uia_element_provider::perform(const access_request& request)
    {
        // Invoke·Toggle·Select·Expand/Collapse·SetValue가 전부 이 문을 지나므로
        // COM 경계 가드도 여기 하나다.
        return guarded(action_failure, [&]() -> HRESULT {
            const ui_tree* tree { nullptr };
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_item(&tree, probe) };
            uia_surface_host* const host { root_->host() };
            // 잠시 숨은 가지의 명령 거절은 종전처럼 비활성으로 답한다.
            if (element == nullptr && tree != nullptr && tree->find(id_) != nullptr && tree->visibly_contains(id_) == false)
                return UIA_E_ELEMENTNOTENABLED;
            if (element == nullptr || tree == nullptr || host == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 비활성과 "손이 닿지 않는 자리"(가둠 뒤·숨은 것)는 클라이언트에게 같은
            // 말이다 — 지금은 안 된다.
            //  - 지어지지 않은 항목은 화면에 없으므로 그 container가 손이 닿는지를 본다. 창 밖으로 밀려난 행이
            //    키보드로 닿는 것과 같다.
            const ui_element_id& reached { probe != nullptr ? container_ : id_ };
            if (element->enabled() == false || access_reachable(*tree, reached) == false)
                return UIA_E_ELEMENTNOTENABLED;
            // 실행 문맥이 그 표면의 키보드 초점을 싣는다 (`ui_action_context::focused`).
            access_request located { request };
            located.focused = host->accessibility_action_focus();
            std::optional<std::vector<input_action>> planned { plan_access_request(*element, located) };
            if (planned.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            // 빈 계획은 "이미 그 상태"다. 누름에는 그 뜻이 없으므로 거절이 된다 —
            // S_OK를 돌려주고 아무 일도 하지 않는 것은 클라이언트를 속이는 것이다.
            if (planned->empty())
                return request.command == access_command::invoke ? UIA_E_INVALIDOPERATION : S_OK;
            // 눌러서 하는 명령(누름·켬끔·고르기)은 마우스 클릭과 같은 순서로 정책 훅 뒤에 실행한다 (`interaction_policy::on_click`).
            // 앱이 클릭 대상으로 상태를 잇는다면, 보조 기술로 누른 것도 같은 대상이어야 다음 동작이 어긋나지 않는다.
            //  - 지어지지 않은 모델 항목은 tree에 없어 정책에 내줄 요소가 없다. 그냥 배분한다.
            if (probe == nullptr && (request.command == access_command::invoke || request.command == access_command::toggle || request.command == access_command::select))
                host->accessibility_clicked(id_, std::move(*planned));
            else
                host->accessibility_dispatch(std::move(*planned));
            // Invoked는 상태 변화가 아니라 발행본 대조로는 알 수 없다 — 배분된
            // 순간이 알릴 수 있는 가장 정직한 시점이다 (쓰기는 비동기다).
            if (request.command == access_command::invoke)
                root_->announce_invoked(*this);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::QueryInterface(REFIID riid, void** object)
    {
        if (object == nullptr)
            return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(IRawElementProviderSimple))
            *object = static_cast<IRawElementProviderSimple*>(this);
        else if (riid == __uuidof(IRawElementProviderSimple2))
            *object = static_cast<IRawElementProviderSimple2*>(this);
        else if (riid == __uuidof(IRawElementProviderFragment))
            *object = static_cast<IRawElementProviderFragment*>(this);
        else if (riid == __uuidof(IInvokeProvider))
            *object = static_cast<IInvokeProvider*>(this);
        else if (riid == __uuidof(IRangeValueProvider))
            *object = static_cast<IRangeValueProvider*>(this);
        else if (riid == __uuidof(IToggleProvider))
            *object = static_cast<IToggleProvider*>(this);
        else if (riid == __uuidof(ISelectionItemProvider))
            *object = static_cast<ISelectionItemProvider*>(this);
        else if (riid == __uuidof(ISelectionProvider))
            *object = static_cast<ISelectionProvider*>(this);
        else if (riid == __uuidof(IExpandCollapseProvider))
            *object = static_cast<IExpandCollapseProvider*>(this);
        else if (riid == __uuidof(IValueProvider))
            *object = static_cast<IValueProvider*>(this);
        else if (riid == __uuidof(ITextProvider))
            *object = static_cast<ITextProvider*>(this);
        else if (riid == __uuidof(IScrollItemProvider))
            *object = static_cast<IScrollItemProvider*>(this);
        else if (riid == __uuidof(IItemContainerProvider))
            *object = static_cast<IItemContainerProvider*>(this);
        else if (riid == __uuidof(IVirtualizedItemProvider))
            *object = static_cast<IVirtualizedItemProvider*>(this);
        else if (riid == __uuidof(IGridProvider))
            *object = static_cast<IGridProvider*>(this);
        else if (riid == __uuidof(IGridItemProvider))
            *object = static_cast<IGridItemProvider*>(this);
        else if (riid == __uuidof(ITableProvider))
            *object = static_cast<ITableProvider*>(this);
        else if (riid == __uuidof(ITableItemProvider))
            *object = static_cast<ITableItemProvider*>(this);
        else if (riid == __uuidof(IScrollProvider))
            *object = static_cast<IScrollProvider*>(this);
        else if (riid == __uuidof(IWindowProvider))
            *object = static_cast<IWindowProvider*>(this);
        else
        {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    ULONG uia_element_provider::AddRef()
    {
        return ++references_;
    }

    ULONG uia_element_provider::Release()
    {
        const ULONG remaining { --references_ };
        if (remaining == 0)
            delete this;
        return remaining;
    }

    HRESULT uia_element_provider::get_ProviderOptions(ProviderOptions* options)
    {
        return guarded([&]() -> HRESULT {
            if (options == nullptr)
                return E_POINTER;
            *options = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
            // 자식 창을 대신하는 요소는 그 창의 기본 provider를 **덮는** provider라고 밝힌다. 밝히지 않으면 UIA가 그 창의
            // 자리를 정하지 못해 그 가지에서 나오는 길(형제 찾기)을 끝없이 돈다 — demo에서 UIA3 client가 그렇게 멈췄다.
            const ui_element* const element { resolve() };
            const uia_surface_host* const host { root_->host() };
            if (element != nullptr && host != nullptr && host->accessibility_embedded_window(*element) != nullptr)
                *options = static_cast<ProviderOptions>(*options | ProviderOptions_OverrideProvider);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::GetPatternProvider(const PATTERNID pattern, IUnknown** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_tree* tree { nullptr };
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_item(&tree, probe) };
            if (element == nullptr)
                return S_OK;
            // 칸의 가상 행은 선택만 대신한다. 행의 펼침이나 실행을 각 칸의 동작으로 내보내지 않는다.
            if (id_.kind == ui_element_kind::table_cell && pattern != UIA_GridItemPatternId && pattern != UIA_TableItemPatternId
                && pattern != UIA_SelectionItemPatternId && pattern != UIA_ScrollItemPatternId && pattern != UIA_VirtualizedItemPatternId)
                return S_OK;
            // 값이 있는 것만 패턴이 된다 — "없는 것은 두지 않는다".
            const access_info info { element->accessibility() };
            switch (pattern)
            {
            case UIA_GridPatternId:
                if (info.role == access_role::table && grid_at(tree, id_).table != nullptr)
                    *result = static_cast<IGridProvider*>(this);
                break;
            case UIA_TablePatternId:
                if (info.role == access_role::table && grid_at(tree, id_).table != nullptr)
                    *result = static_cast<ITableProvider*>(this);
                break;
            case UIA_GridItemPatternId:
                if (id_.kind == ui_element_kind::table_cell)
                    *result = static_cast<IGridItemProvider*>(this);
                break;
            case UIA_TableItemPatternId:
                if (id_.kind == ui_element_kind::table_cell)
                    *result = static_cast<ITableItemProvider*>(this);
                break;
            case UIA_InvokePatternId:
                if (invokable(info) && plan_access_request(*element, access_request { access_command::invoke }).has_value())
                    *result = static_cast<IInvokeProvider*>(this);
                break;
            case UIA_RangeValuePatternId:
                if (info.range.has_value())
                    *result = static_cast<IRangeValueProvider*>(this);
                break;
            case UIA_TogglePatternId:
                if (info.checked.has_value())
                    *result = static_cast<IToggleProvider*>(this);
                break;
            case UIA_SelectionItemPatternId:
                if (info.selected.has_value())
                    *result = static_cast<ISelectionItemProvider*>(this);
                break;
            case UIA_SelectionPatternId:
                // 항목의 `get_SelectionContainer`와 같은 술어다 — 내주는 container가
                // 곧 이 패턴을 내건다.
                if (access_selection_container(info))
                    *result = static_cast<ISelectionProvider*>(this);
                break;
            case UIA_ScrollItemPatternId:
                // 흘리는 창 **안에** 있을 때만 뜻이 있다. 창이 없으면 들일 자리가
                // 없고, 그것을 매 요소마다 root에서 다시 찾지 않도록 tree가
                // 배치 부모 색인으로 답한다.
                //  - **그 창의 막대는 그 창의 내용이 아니다.** 창이 자기 안에
                //    세우는 손잡이라 배치로는 안에 있지만, 자기를 자기 안으로
                //    들이라는 명령은 없는 일이다 ("상태와 기능은 서로 일치해야
                //    한다"). 그 판정을 술어 하나가 쥔다 (`access_scroll_item`).
                //  - 지어지지 않은 모델 항목은 모델이 흘릴 길을 답한다 (`access_realize`).
                //  - 표면이 내용을 흘리면(작업 영역보다 긴 popup) 흘리는 창 밖의 요소도 들일 자리가 있다.
                if (tree != nullptr && (probe != nullptr ? item_container(*tree, nullptr) != nullptr : access_scroll_item(*tree, id_) || root_->host()->accessibility_content_scrollable()))
                    *result = static_cast<IScrollItemProvider*>(this);
                break;
            case UIA_ItemContainerPatternId:
                // 창 밖 항목까지 찾는 container만이다 — tree의 자식이 전부인 container는 형제 순회로 충분하다.
                if (probe == nullptr && element->access_leaf() == false && element->access_items() != nullptr)
                    *result = static_cast<IItemContainerProvider*>(this);
                break;
            case UIA_VirtualizedItemPatternId:
                // 모델 container의 항목이다. 지어진 뒤에도 내건다 — 클라이언트가 쥔 패턴이 행이 지어졌다고 사라지지
                // 않는다 (지어진 항목의 Realize는 창 안으로 들이기다).
                if (tree != nullptr && item_container(*tree, nullptr) != nullptr)
                    *result = static_cast<IVirtualizedItemProvider*>(this);
                break;
            case UIA_ExpandCollapsePatternId:
                if (info.expanded.has_value())
                    *result = static_cast<IExpandCollapseProvider*>(this);
                break;
            case UIA_ScrollPatternId:
                if (info.scroll.has_value())
                    *result = static_cast<IScrollProvider*>(this);
                break;
            case UIA_WindowPatternId:
                // modal인지를 이 패턴으로 묻는 client가 있다. 창의 조작은 하지 않는다.
                if (modal_dialog(*element))
                    *result = static_cast<IWindowProvider*>(this);
                break;
            case UIA_ValuePatternId:
                // 텍스트 칸은 글이 비어도 값 패턴이다 — 빈 글이 곧 값이다.
                if (info.role == access_role::edit || info.role == access_role::combo_box || info.value.empty() == false)
                    *result = static_cast<IValueProvider*>(this);
                break;
            case UIA_TextPatternId:
                // 문서를 내주는 텍스트 칸만이다 — caret·선택·구간 질의가 전부
                // 그 문서 위에서 선다.
                if (probe == nullptr && info.role == access_role::edit && text_document_of(*element).has_value())
                    *result = static_cast<ITextProvider*>(this);
                break;
            default:
                break;
            }
            if (*result != nullptr)
                AddRef();
            return S_OK;
        });
    }

    HRESULT uia_element_provider::GetPropertyValue(const PROPERTYID property, VARIANT* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            result->vt = VT_EMPTY;
            const ui_tree* tree { nullptr };
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_item(&tree, probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            switch (property)
            {
            case UIA_PositionInSetPropertyId:
            case UIA_SizeOfSetPropertyId:
            case UIA_LevelPropertyId: {
                // 모델 container의 항목은 모델 전체에서의 자리를 답한다. 지어진 행만 세면 "30개 중 3번째"가 된다.
                std::size_t index { 0 };
                const ui_element* const container { item_container(*tree, &index) };
                if (container == nullptr)
                    break;
                const access_item_position position { container->access_items()->access_item_position_of(index) };
                // 자리가 없는 줄(가상 목록의 제목·구분 줄)은 수와 자리를 답하지 않는다.
                if (position.size == 0u && property != UIA_LevelPropertyId)
                    break;
                if (property == UIA_PositionInSetPropertyId)
                    set_int(*result, static_cast<int>(position.position));
                else if (property == UIA_SizeOfSetPropertyId)
                    set_int(*result, static_cast<int>(position.size));
                else if (position.depth > 0 || element->accessibility().expanded.has_value())
                    // 깊이는 계층의 항목만 말한다 (UIA Level은 1부터). 평평한 목록의 행에 단계를 붙이지 않는다.
                    set_int(*result, position.depth + 1);
                break;
            }
            case UIA_NamePropertyId:
                result->vt = VT_BSTR;
                if (id_.kind == ui_element_kind::table_cell)
                {
                    const auto cell { grid_at(tree, id_, container_) };
                    if (cell.table == nullptr)
                        return UIA_E_ELEMENTNOTAVAILABLE;
                    const auto& config { cell.table->config() };
                    const auto& item { cell.table->body().model()[cell.row] };
                    const auto& column { config.columns[cell.column] };
                    const auto value { config.cell_text ? config.cell_text(item, cell.row, column) : item.label };
                    result->bstrVal = bstr_from_utf8(value);
                }
                else
                    result->bstrVal = bstr_from_utf8(element->accessibility().name);
                break;
            case UIA_HelpTextPropertyId: {
                // 커스텀 콘텐츠는 접근 tree에 들지 않으므로 원래 문자열이 설명을 맡는다.
                // 글자 버튼처럼 이름이 이미 있는 컨트롤도 이름과 도움말을 따로 읽을 수 있다.
                // 입력 칸의 오류 글이 있으면 그것이 먼저다 — 사용자가 지금 들어야 하는 것이 그 글이다.
                //  - 변화 알림과 같은 함수로 읽는다 (`access_info_of`). 둘이 다르면 알린 글과 읽히는 글이 어긋난다.
                const access_info info { access_info_of(*element) };
                result->vt = VT_BSTR;
                result->bstrVal = bstr_from_utf8(help_text_of(info));
                break;
            }
            case UIA_LiveSettingPropertyId:
                if (const access_live live { access_info_of(*element).live }; live != access_live::off)
                    set_int(*result, static_cast<int>(live_setting_of(live)));
                break;
            case UIA_FullDescriptionPropertyId: {
                const access_info info { element->accessibility() };
                if (info.error.empty() == false)
                {
                    result->vt = VT_BSTR;
                    result->bstrVal = bstr_from_utf8(info.error);
                }
                break;
            }
            case UIA_IsDataValidForFormPropertyId:
                if (element->accessibility().role == access_role::edit || element->accessibility().role == access_role::combo_box)
                    set_bool(*result, element->accessibility().invalid == false);
                break;
            case UIA_ControlTypePropertyId:
                set_int(*result, control_type_for(element->accessibility().role));
                break;
            case UIA_IsDialogPropertyId:
                // 화면 읽기가 대화상자로 알고 제목과 내용을 읽는 표지다. 뒤의 내용은 접근 tree에 없으므로 가둔 것만 단다.
                if (modal_dialog(*element))
                    set_bool(*result, true);
                break;
            case UIA_AutomationIdPropertyId: {
                const std::wstring identifier { automation_id_of(id_) };
                result->vt = VT_BSTR;
                result->bstrVal = SysAllocStringLen(identifier.data(), static_cast<UINT>(identifier.size()));
                break;
            }
            case UIA_OrientationPropertyId: {
                const std::optional<access_orientation> orientation { element->accessibility().orientation };
                if (orientation.has_value())
                {
                    result->vt = VT_I4;
                    result->lVal = *orientation == access_orientation::horizontal ? OrientationType_Horizontal : OrientationType_Vertical;
                }
                break;
            }
            case UIA_IsEnabledPropertyId:
                set_bool(*result, element->enabled());
                break;
            case UIA_IsKeyboardFocusablePropertyId: {
                // 보조 버튼(`set_tab_stop(false)`)은 여기서 거짓이 된다 —
                // 키보드로 갈 수 없는 자리를 갈 수 있다고 말하지 않는다.
                //  - 알릴 초점이 선 메뉴 항목은 참이다. 방향키로 닿은 자리라, 초점은 있는데 초점을 받을 수 없다고
                //    답하면 두 속성이 어긋난다.
                const uia_surface_host* const host { root_->host() };
                set_bool(*result, element->focusable() || (host != nullptr && host->accessibility_focus() == id_));
                break;
            }
            case UIA_HasKeyboardFocusPropertyId: {
                const uia_surface_host* const host { root_->host() };
                set_bool(*result, host != nullptr && host->accessibility_focus() == id_);
                break;
            }
            case UIA_IsOffscreenPropertyId:
            {
                UiaRect bounds {};
                const HRESULT read { get_BoundingRectangle(&bounds) };
                if (FAILED(read))
                    return read;
                // 내용의 잘라내기와 popup의 가시 영역을 모두 거친다. 보이는 요소의 화면 밖 판정은 UIA 기본값에 맡긴다.
                if (bounds.width <= 0.0 || bounds.height <= 0.0)
                    set_bool(*result, true);
                break;
            }
            case UIA_IsControlElementPropertyId:
            case UIA_IsContentElementPropertyId:
                set_bool(*result, true);
                break;
            case UIA_IsPasswordPropertyId:
                set_bool(*result, element->accessibility().secret);
                break;
            case UIA_LandmarkTypePropertyId:
                if (element->accessibility().role == access_role::navigation)
                    set_int(*result, UIA_NavigationLandmarkTypeId);
                break;
            case UIA_HeadingLevelPropertyId:
                if (const access_info info { element->accessibility() }; info.role == access_role::heading)
                    set_int(*result, static_cast<int>(heading_level_of(info)));
                break;
            case UIA_ItemStatusPropertyId: {
                const access_info info { element->accessibility() };
                if (const std::u8string_view status { sort_status_of(info) }; status.empty() == false)
                {
                    result->vt = VT_BSTR;
                    result->bstrVal = bstr_from_utf8(status);
                }
                break;
            }
            case UIA_AriaPropertiesPropertyId: {
                const access_info info { element->accessibility() };
                if (const std::u8string_view aria { aria_sort_of(info) }; aria.empty() == false)
                {
                    result->vt = VT_BSTR;
                    result->bstrVal = bstr_from_utf8(aria);
                }
                break;
            }
            case UIA_AcceleratorKeyPropertyId: {
                // 메뉴 항목의 단축키다 ("Ctrl+O"). 부가 정보 글은 여기 오지 않는다 (`menu_trailing_kind::detail`).
                // 순서를 옮길 수 있는 행·탭은 옮기는 키다. UIA에는 사용자 지정 동작이 없어 키를 알리는 것이 그 길을 알리는 자리다.
                const access_info info { element->accessibility() };
                if (const std::u8string keys { info.accelerator_key.empty() ? move_keys_of(*element, info) : info.accelerator_key }; keys.empty() == false)
                {
                    result->vt = VT_BSTR;
                    result->bstrVal = bstr_from_utf8(keys);
                }
                break;
            }
            case UIA_AccessKeyPropertyId: {
                // 메뉴 막대 항목의 "Alt+F"다. 없는 요소는 비워 UIA 기본(빈 글)을 따른다.
                const access_info info { element->accessibility() };
                if (info.access_key.empty() == false)
                {
                    result->vt = VT_BSTR;
                    result->bstrVal = bstr_from_utf8(info.access_key);
                }
                break;
            }
            default:
                break;
            }
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_HostRawElementProvider(IRawElementProviderSimple** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            // 요소는 대개 자기 HWND가 없다 — host 창은 fragment root의 몫이다.
            *result = nullptr;
            // 자식 창을 대신하는 요소(웹뷰 자리표)는 그 창이 host다. UIA가 이 요소와 그 창을 한 요소로 합치고,
            // 그 창의 HWND 가지(페이지의 tree)가 이 요소의 자식으로 선다.
            const ui_element* const element { resolve() };
            const uia_surface_host* const host { root_->host() };
            const HWND window { element != nullptr && host != nullptr ? host->accessibility_embedded_window(*element) : nullptr };
            if (window == nullptr || IsWindow(window) == FALSE)
                return S_OK;
            return UiaHostProviderFromHwnd(window, result);
        });
    }

    HRESULT uia_element_provider::Navigate(const NavigateDirection direction, IRawElementProviderFragment** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_tree* tree { nullptr };
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_item(&tree, probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 지어지지 않은 항목은 접근 tree에 서지 않는다. 부모만 있다 (그 container). 형제·자식 순회는 지어진
            // 행끼리다 — 들이기(Realize) 뒤에 그 행이 형제 줄에 선다.
            if (probe != nullptr)
            {
                if (direction == NavigateDirection_Parent)
                    *result = root_->make_element_provider(container_);
                return S_OK;
            }

            switch (direction)
            {
            case NavigateDirection_Parent: {
                const ui_element* const parent { access_parent(*tree, id_) };
                if (parent == nullptr)
                {
                    // 감싸는 접근 요소가 없으면 부모는 표면 root다.
                    root_->AddRef();
                    *result = static_cast<IRawElementProviderFragment*>(root_);
                    return S_OK;
                }
                *result = root_->make_element_provider(parent->id());
                return S_OK;
            }
            case NavigateDirection_FirstChild:
            case NavigateDirection_LastChild: {
                // 형제 줄과 **같은 줄을 읽는다** (표면 root가 최상위를 읽는 것과
                // 같다). 여기서만 요소를 들고 자식을 다시 접으면 뒤로 훑은 답이
                // 앞으로 훑은 답과 갈린다 — 같은 id가 둘 선 화면이 그 자리다.
                const std::vector<const ui_element*>& children { tree->access_children_of(*element) };
                if (children.empty())
                    return S_OK;
                const ui_element* const child { direction == NavigateDirection_FirstChild ? children.front() : children.back() };
                *result = root_->make_element_provider(child->id());
                return S_OK;
            }
            case NavigateDirection_NextSibling:
            case NavigateDirection_PreviousSibling: {
                // tree가 생성 때 지은 색인이 답한다 — 형제마다 root에서 부모를
                // 다시 찾으면 긴 평면 목록의 순회가 형제 수의 제곱이 된다.
                const ui_element* const sibling { access_sibling(*tree, id_, direction == NavigateDirection_NextSibling) };
                if (sibling != nullptr)
                    *result = root_->make_element_provider(sibling->id());
                return S_OK;
            }
            default:
                return S_OK;
            }
        });
    }

    HRESULT uia_element_provider::GetRuntimeId(SAFEARRAY** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            // id만으로 짓는다. 지어지지 않은 모델 항목은 tree에 없으므로, root가 번호를 나눠 주고 사라진 것을 거두면
            // 살아 있는 항목의 값이 바뀐다.
            //  - [표식, kind, owner의 code unit]이다. 칸의 id(행 키·열 키)는 표를 담지 않아, kind 뒤에 본문 owner의 길이와
            //    code unit을 앞세운다. 길이가 있어 두 문자열의 경계가 섞이지 않고, 칸이 아닌 id와는 kind가 다르다.
            std::vector<int> identifiers { UiaAppendRuntimeId, static_cast<int>(id_.kind) };
            if (id_.kind == ui_element_kind::table_cell)
            {
                identifiers.push_back(static_cast<int>(container_.owner.size()));
                identifiers.insert(identifiers.end(), container_.owner.begin(), container_.owner.end());
            }
            identifiers.insert(identifiers.end(), id_.owner.begin(), id_.owner.end());
            SAFEARRAY* const array { SafeArrayCreateVector(VT_I4, 0, static_cast<ULONG>(identifiers.size())) };
            if (array == nullptr)
                return E_OUTOFMEMORY;
            for (LONG index = 0; index < static_cast<LONG>(identifiers.size()); ++index)
            {
                int value { identifiers[static_cast<std::size_t>(index)] };
                if (FAILED(SafeArrayPutElement(array, &index, &value)))
                {
                    static_cast<void>(SafeArrayDestroy(array));
                    return E_FAIL;
                }
            }
            *result = array;
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_BoundingRectangle(UiaRect* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = {};
            const ui_tree* tree { nullptr };
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_item(&tree, probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 지어지지 않은 항목은 자리가 없다 (빈 사각형 — 화면 밖).
            std::optional<rect_f> bounds {};
            if (id_.kind == ui_element_kind::table_cell)
            {
                const auto cell { grid_at(tree, id_, container_) };
                if (cell.table == nullptr)
                    return UIA_E_ELEMENTNOTAVAILABLE;
                const auto* const row { tree->find(cell.table->body().access_item_id(cell.row)) };
                if (row != nullptr)
                {
                    if (const auto visible { tree->visible_bounds(*row) }; visible.has_value())
                        bounds = cell.table->visible_cell_bounds(*visible, cell.column);
                }
            }
            else if (probe == nullptr)
                bounds = tree->visible_bounds(*element);
            // 조상의 잘라내기를 거친 사각형이다 — 스크롤로 잘린 행이 화면 밖
            // 사각형을 내면 안 된다 (accessibility-design.md).
            const uia_surface_host* const host { root_->host() };
            if (bounds.has_value() && host != nullptr)
                bounds = host->accessibility_client_bounds(*bounds);
            if (bounds.has_value() == false)
                return S_OK;
            POINT origin { 0, 0 };
            if (host != nullptr)
            {
                if (const HWND window { host->accessibility_window() }; window != nullptr)
                    static_cast<void>(ClientToScreen(window, &origin));
            }
            // bounds는 이미 물리 client 픽셀이다 — 배율을 곱하면 이중 배율이다
            // (`text_screen_rect`와 같은 걸음).
            result->left = static_cast<double>(origin.x) + static_cast<double>(bounds->x);
            result->top = static_cast<double>(origin.y) + static_cast<double>(bounds->y);
            result->width = static_cast<double>(bounds->width);
            result->height = static_cast<double>(bounds->height);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::GetEmbeddedFragmentRoots(SAFEARRAY** result)
    {
        if (result == nullptr)
            return E_POINTER;
        *result = nullptr;
        return S_OK;
    }

    HRESULT uia_element_provider::SetFocus()
    {
        return guarded(action_failure, [&]() -> HRESULT {
            const ui_tree* tree { nullptr };
            const ui_element* const element { resolve(&tree) };
            uia_surface_host* const host { root_->host() };
            if (element == nullptr && tree != nullptr && tree->find(id_) != nullptr && tree->visibly_contains(id_) == false)
                return UIA_E_INVALIDOPERATION;
            if (element == nullptr || tree == nullptr || host == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 자리가 아니거나 손이 닿지 않으면 청하지 않는다. 청해도 서지 않을 것을
            // S_OK로 답하면 클라이언트가 초점이 옮겨 갔다고 믿는다.
            if (element->focusable() == false || access_reachable(*tree, id_) == false)
                return UIA_E_INVALIDOPERATION;
            // 초점은 입력 상태라 여기서 세울 수 없다 — input thread에 청한다
            // (accessibility-action-design.md).
            host->accessibility_request_focus(id_);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_FragmentRoot(IRawElementProviderFragmentRoot** result)
    {
        if (result == nullptr)
            return E_POINTER;
        return root_->get_FragmentRoot(result);
    }

    HRESULT uia_element_provider::ShowContextMenu()
    {
        // 키보드의 Shift+F10·메뉴 키와 같은 액션이다 (요소의 `right_click`). 없으면 할 수 없는 일이다.
        return perform(access_request { access_command::show_context_menu });
    }

    HRESULT uia_element_provider::Invoke()
    {
        return perform(access_request { access_command::invoke });
    }

    HRESULT uia_element_provider::ScrollIntoView()
    {
        return guarded(action_failure, [&]() -> HRESULT {
            const ui_tree* tree { nullptr };
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_item(&tree, probe) };
            uia_surface_host* const host { root_->host() };
            if (element == nullptr || tree == nullptr || host == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 지어지지 않은 항목은 들이기와 같다.
            if (probe != nullptr)
                return Realize();
            if (access_reachable(*tree, id_) == false)
                return UIA_E_ELEMENTNOTENABLED;
            // 내걸 때와 같은 술어를 쓴다 — 패턴이 서지 않는 자리는 실행도 없다.
            const bool within_window { access_scroll_item(*tree, id_) };
            if (within_window == false && host->accessibility_content_scrollable() == false)
                return UIA_E_INVALIDOPERATION;
            // 초점 되살리기와 **같은 길**이다. 얼마나 흘릴지는 그 창이 답하고,
            // 이미 보이면 빈 목록이다 — 그때 S_OK로 답하는 것은 다른 절대 명령이
            // "이미 그 상태"에 답하는 것과 같은 규약이다
            // (accessibility-action-design.md).
            rect_f shown { element->bounds() };
            std::vector<input_action> actions { within_window ? route_reveal(*tree, id_, &shown) : std::vector<input_action> {} };
            // 내부 창이 흐른 뒤 항목이 보일 구간을 잇는다. 큰 컨테이너 전체를 들이면 항목이 반대쪽 끝에 가려진다.
            host->accessibility_reveal(shown);
            if (actions.empty() == false)
                host->accessibility_dispatch(std::move(actions));
            return S_OK;
        });
    }

    HRESULT uia_element_provider::SetValue(const double value)
    {
        return guarded(action_failure, [&]() -> HRESULT {
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_value(probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const access_info info { element->accessibility() };
            if (info.range.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            // 범위 밖은 UIA의 약속대로 인자 오류다 — 자르지 않는다. 무엇을 잘못
            // 말했는지 클라이언트가 알아야 한다.
            // 경계도 읽어 준 그 십진 값으로 견준다. 클라이언트가 Minimum으로 읽은 값(0.1)을 그대로 되돌려 정할 때
            // float의 이진 오차(0.100000001)보다 작다며 범위 밖이 되지 않게 한다.
            if (value < range_number(info.range->minimum) || value > range_number(info.range->maximum))
                return E_INVALIDARG;
            // 읽기 전용에는 접근 거부가 UIA의 낱말이다 (표시 전용 막대·진행률).
            BOOL read_only { TRUE };
            if (const HRESULT read { get_IsReadOnly(&read_only) }; FAILED(read))
                return read;
            if (read_only != FALSE)
                return E_ACCESSDENIED;
            return perform(access_request { access_command::set_value, static_cast<float>(value) });
        });
    }

    HRESULT uia_element_provider::get_Value(double* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = 0.0;
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_value(probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const access_info info { element->accessibility() };
            if (info.range.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            *result = range_number(info.range->value);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_IsReadOnly(BOOL* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = TRUE;
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_value(probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 값을 정할 수 있는가는 **계획이** 답한다. 지금 값으로 물으므로 할 일이
            // 없어(빈 목록), 답이 갈리는 자리는 오직 "이 요소가 절대 값을 받는가"다 —
            // 표시 전용 막대·진행률과 절대 factory(`change_to`·`scroll_to`)가 없는
            // 막대가 참이 되고, 절대 메시지를 가진 막대·스크롤 막대가 거짓이 된다.
            //  - 텍스트 칸은 편집 파이프라인의 유무가 가른다 —
            //    signature가 같은 두 interface(IRangeValueProvider·IValueProvider)의
            //    질문을 여기 하나가 함께 답하고, 범위와 문서는 겹치지 않는다.
            //  - 비활성은 보지 않는다 — `IsEnabled`가 이미 답하는 다른 질문이다.
            const access_info info { element->accessibility() };
            // 글은 지어진 칸에만 쓸 수 있다 (`SetValue(LPCWSTR)`). 지어지지 않은 항목의 글 칸은 읽기 전용이라고 답한다.
            if (probe != nullptr && (info.role == access_role::edit || info.role == access_role::combo_box))
                return S_OK;
            if ((info.role == access_role::edit || info.role == access_role::combo_box) && element->text_input().has_value())
            {
                const uia_surface_host* const host { root_->host() };
                *result = element->text_input()->read_only == false && host != nullptr && host->accessibility_text_target(id_.kind).has_value() ? FALSE : TRUE;
                return S_OK;
            }
            const float current { info.range.has_value() ? info.range->value : 0.0f };
            *result = plan_access_request(*element, access_request { access_command::set_value, current }).has_value() ? FALSE : TRUE;
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_Maximum(double* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = 0.0;
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_value(probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const access_info info { element->accessibility() };
            if (info.range.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            *result = range_number(info.range->maximum);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_Minimum(double* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = 0.0;
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_value(probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const access_info info { element->accessibility() };
            if (info.range.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            *result = range_number(info.range->minimum);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_LargeChange(double* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = 0.0;
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_value(probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 걸음의 크기는 element가 정하고 `access_range::page`가 알린다. 비워 둔 요소(막대·스크롤 막대·진행률)는 0이다.
            const access_info info { element->accessibility() };
            if (info.range.has_value())
                *result = range_number(info.range->page);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_SmallChange(double* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = 0.0;
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_value(probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const access_info info { element->accessibility() };
            if (info.range.has_value())
                *result = range_number(info.range->step);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::Toggle()
    {
        return perform(access_request { access_command::toggle });
    }

    HRESULT uia_element_provider::get_ToggleState(ToggleState* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = ToggleState_Off;
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_value(probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const access_info info { element->accessibility() };
            if (info.checked.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            *result = toggle_state_of(info);
            return S_OK;
        });
    }

    // IWindowProvider다. modal 대화상자가 내건다. 대화상자는 OS 창이 아니라 tree 안의 요소라 창의 조작(닫기, 크기와
    // 자리 바꾸기)은 받지 않는다 — 닫는 길은 안의 단추와 Esc다.
    template<typename value_type>
    HRESULT uia_element_provider::window_answer(value_type* result, const value_type value) const
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            if (resolve() == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            *result = value;
            return S_OK;
        });
    }

    HRESULT uia_element_provider::SetVisualState(const WindowVisualState)
    {
        return UIA_E_INVALIDOPERATION;
    }

    HRESULT uia_element_provider::Close()
    {
        return UIA_E_INVALIDOPERATION;
    }

    HRESULT uia_element_provider::WaitForInputIdle(const int, BOOL* result)
    {
        if (result == nullptr)
            return E_POINTER;
        *result = FALSE;
        return UIA_E_INVALIDOPERATION;
    }

    HRESULT uia_element_provider::get_CanMaximize(BOOL* result)
    {
        return window_answer(result, FALSE);
    }

    HRESULT uia_element_provider::get_CanMinimize(BOOL* result)
    {
        return window_answer(result, FALSE);
    }

    HRESULT uia_element_provider::get_IsModal(BOOL* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = FALSE;
            const ui_element* const element { resolve() };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            *result = modal_dialog(*element) ? TRUE : FALSE;
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_WindowVisualState(WindowVisualState* result)
    {
        return window_answer(result, WindowVisualState_Normal);
    }

    HRESULT uia_element_provider::get_WindowInteractionState(WindowInteractionState* result)
    {
        return window_answer(result, WindowInteractionState_ReadyForUserInteraction);
    }

    HRESULT uia_element_provider::get_IsTopmost(BOOL* result)
    {
        return window_answer(result, FALSE);
    }

    HRESULT uia_element_provider::Select()
    {
        return perform_selection(access_command::select);
    }

    HRESULT uia_element_provider::AddToSelection()
    {
        // 다중 선택 container의 항목이면 앱이 받는 더하기 명령이다. 단일 선택에서는 이미 골라진 것을
        // 다시 더하는 것만 뜻이 통하고(할 일 없음), 그 밖은 받는 앱이 없어 무효다.
        return perform_selection(access_command::add_to_selection);
    }

    HRESULT uia_element_provider::RemoveFromSelection()
    {
        // 단일 선택은 고름을 비울 수 없다 — 골라진 것을 빼는 명령은 받는 앱이 없어 무효이고, 골라지지 않은 것을
        // 빼는 것은 할 일이 없다. 다중 선택이면 앱이 받는 빼기 명령이다.
        return perform_selection(access_command::remove_from_selection);
    }

    HRESULT uia_element_provider::perform_selection(const access_command command)
    {
        // 항목을 감싼 container가 여러 항목을 함께 고르는지를 실어 보낸다 — 고르기의 "이미 골라짐"이 그것에
        // 따라 갈린다 (`access_request::multiple_selection`).
        bool multiple { false };
        const auto read_multiple = [&]() -> HRESULT {
            const ui_tree* tree { nullptr };
            std::unique_ptr<ui_element> probe {};
            if (resolve_item(&tree, probe) == nullptr || tree == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            if (probe != nullptr)
            {
                const ui_element* const container { tree->find(container_) };
                multiple = container != nullptr && container->accessibility().multiple_selection;
            }
            else
                multiple = access_multiple_selection(*tree, id_);
            return S_OK;
        };
        const HRESULT read { guarded(action_failure, read_multiple) };
        if (FAILED(read))
            return read;
        access_request request { command };
        request.multiple_selection = multiple;
        return perform(request);
    }

    HRESULT uia_element_provider::get_IsSelected(BOOL* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = FALSE;
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_item(nullptr, probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const access_info info { element->accessibility() };
            if (info.selected.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            *result = *info.selected ? TRUE : FALSE;
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_SelectionContainer(IRawElementProviderSimple** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_tree* tree { nullptr };
            std::unique_ptr<ui_element> probe {};
            if (resolve_item(&tree, probe) == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 지어지지 않은 항목은 쥔 container가 곧 선택 container다.
            if (probe != nullptr)
            {
                *result = root_->make_element_provider(container_);
                return S_OK;
            }
            // 감싸는 가장 안쪽 **선택 container**다 — Selection 패턴을 내걸지 않는
            // 부모를 내주면 SelectionItem의 짝 계약이 깨진다. 묶음 밖의
            // 홀로 선 라디오는 container가 없다 (빈 답).
            const ui_element* const container { access_selection_container_of(*tree, id_) };
            if (container == nullptr)
                return S_OK;
            *result = root_->make_element_provider(container->id());
            return S_OK;
        });
    }

    HRESULT uia_element_provider::GetSelection(SAFEARRAY** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_element* const element { resolve() };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // signature가 같은 두 interface(ISelectionProvider·ITextProvider)를
            // 하나가 답한다 — container면 골라진 항목들, 텍스트 칸이면 선택 구간.
            const access_info info { element->accessibility() };
            if (access_selection_container(info))
            {
                // 모델 container는 모델이 답한다 — 창 밖의 고른 항목까지 한계 없이 담긴다. 지어지지 않은 항목의
                // provider는 이 container를 쥐고 모델로 답한다.
                const std::vector<ui_element_id> selected { access_selected_ids(*element) };
                const ui_tree* const tree { root_->host()->accessibility_tree() };
                SAFEARRAY* const array { SafeArrayCreateVector(VT_UNKNOWN, 0, static_cast<ULONG>(selected.size())) };
                if (array == nullptr)
                    return E_OUTOFMEMORY;
                for (LONG index = 0; index < static_cast<LONG>(selected.size()); ++index)
                {
                    const ui_element_id& item { selected[static_cast<std::size_t>(index)] };
                    const bool built { tree != nullptr && tree->find(item) != nullptr };
                    uia_element_provider* const provider { root_->make_element_provider(item, built ? ui_element_id {} : id_) };
                    const HRESULT put { SafeArrayPutElement(array, &index, static_cast<IRawElementProviderSimple*>(provider)) };
                    // SafeArray가 자기 참조를 쥐었다 (실패했으면 아무도 쥐지 않았다).
                    provider->Release();
                    if (FAILED(put))
                    {
                        static_cast<void>(SafeArrayDestroy(array));
                        return E_FAIL;
                    }
                }
                *result = array;
                return S_OK;
            }
            const std::optional<access_text_document> document { text_document_of(*element) };
            if (document.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            SAFEARRAY* const array { SafeArrayCreateVector(VT_UNKNOWN, 0, 1) };
            if (array == nullptr)
                return E_OUTOFMEMORY;
            LONG index { 0 };
            uia_text_range_provider* const range {
                new uia_text_range_provider { *root_, id_, std::min(document->caret, document->anchor), std::max(document->caret, document->anchor) },
            };
            const HRESULT put { SafeArrayPutElement(array, &index, static_cast<ITextRangeProvider*>(range)) };
            range->Release();
            if (FAILED(put))
            {
                static_cast<void>(SafeArrayDestroy(array));
                return E_FAIL;
            }
            *result = array;
            return S_OK;
        });
    }

    HRESULT uia_element_provider::GetVisibleRanges(SAFEARRAY** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_tree* tree {};
            const ui_element* const element { resolve(&tree) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const std::optional<access_text_document> document { text_document_of(*element) };
            if (document.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            std::vector<visible_text_ranges::span> spans {};
            const auto* const host { root_->host() };
            if (host != nullptr && tree->visibly_contains(id_))
            {
                auto clip { tree->visible_bounds(*element) };
                if (clip.has_value())
                    clip = host->accessibility_client_bounds(*clip);
                if (clip.has_value() && clip->width > 0.0f && clip->height > 0.0f)
                {
                    clip->y += static_cast<float>(host->accessibility_content_offset_y());
                    if (const auto* input { dynamic_cast<const text_input_element*>(element) })
                        spans = visible_text_ranges::of(*input, *clip);
                    else if (const auto* area { dynamic_cast<const text_area_element*>(element) })
                        spans = visible_text_ranges::of(*area, *clip);
                    else
                        spans.push_back({ 0, document->text.size() });
                }
            }
            if (spans.empty())
                spans.push_back({});
            std::unique_ptr<SAFEARRAY, decltype(&SafeArrayDestroy)> array {
                SafeArrayCreateVector(VT_UNKNOWN, 0, static_cast<ULONG>(spans.size())), &SafeArrayDestroy
            };
            if (array == nullptr)
                return E_OUTOFMEMORY;
            LONG index { 0 };
            for (const auto& span : spans)
            {
                auto* const range { new uia_text_range_provider { *root_, id_, span.begin, span.end } };
                const HRESULT put { SafeArrayPutElement(array.get(), &index, static_cast<ITextRangeProvider*>(range)) };
                range->Release();
                if (FAILED(put))
                    return put;
                ++index;
            }
            *result = array.release();
            return S_OK;
        });
    }

    HRESULT uia_element_provider::RangeFromChild(IRawElementProviderSimple* child, ITextRangeProvider** result)
    {
        static_cast<void>(child);
        if (result == nullptr)
            return E_POINTER;
        *result = nullptr;
        // 텍스트 칸 안에 자식 요소가 없다.
        return E_INVALIDARG;
    }

    HRESULT uia_element_provider::RangeFromPoint(const UiaPoint point, ITextRangeProvider** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_element* const element { resolve() };
            const uia_surface_host* const host { root_->host() };
            if (element == nullptr || host == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            if (text_document_of(*element).has_value() == false)
                return UIA_E_INVALIDOPERATION;
            // 좌표를 문서 offset으로 옮기는 것은 표면의 몫이다 (측정 함수가
            // 그쪽에 산다). 모르면 문서 머리의 빈 구간이다.
            const std::optional<std::size_t> offset { host->accessibility_text_offset(id_, static_cast<float>(point.x), static_cast<float>(point.y)) };
            const std::size_t position { offset.value_or(0) };
            *result = new uia_text_range_provider { *root_, id_, position, position };
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_DocumentRange(ITextRangeProvider** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_element* const element { resolve() };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const std::optional<access_text_document> document { text_document_of(*element) };
            if (document.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            *result = new uia_text_range_provider { *root_, id_, 0, document->text.size() };
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_SupportedTextSelection(SupportedTextSelection* result)
    {
        if (result == nullptr)
            return E_POINTER;
        // 이 저장소의 텍스트 선택은 하나뿐이다.
        *result = SupportedTextSelection_Single;
        return S_OK;
    }

    HRESULT uia_element_provider::get_CanSelectMultiple(BOOL* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            // container가 다중 선택을 알렸을 때만 참이다 (`access_info::multiple_selection`).
            // 라디오 묶음·탭 막대·보통 목록은 하나뿐이다.
            *result = FALSE;
            const ui_element* const element { resolve() };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            *result = element->accessibility().multiple_selection ? TRUE : FALSE;
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_IsSelectionRequired(BOOL* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = FALSE;
            const ui_element* const element { resolve() };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const access_info info { element->accessibility() };
            if (access_selection_container(info) == false)
                return UIA_E_INVALIDOPERATION;
            // 다중 선택은 모두 빼서 비울 수 있다.
            if (info.multiple_selection)
                return S_OK;
            // 이 저장소의 선택은 비울 수 없다 — 골라진 것을 다시 골라도 아무 일도
            // 없고 `RemoveFromSelection`은 무효다. 그래서 지금 하나가 골라져
            // 있으면 앞으로도 언제나 하나다. 아직 아무것도 고르지 않은 묶음만
            // 빈 채로 남을 수 있다.
            *result = access_selected_ids(*element).empty() ? FALSE : TRUE;
            return S_OK;
        });
    }

    HRESULT uia_element_provider::Expand()
    {
        return perform(access_request { access_command::expand });
    }

    HRESULT uia_element_provider::Collapse()
    {
        return perform(access_request { access_command::collapse });
    }

    HRESULT uia_element_provider::get_ExpandCollapseState(ExpandCollapseState* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = ExpandCollapseState_Collapsed;
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_item(nullptr, probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const access_info info { element->accessibility() };
            if (info.expanded.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            *result = *info.expanded ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
            return S_OK;
        });
    }

    HRESULT uia_element_provider::SetValue(const LPCWSTR value)
    {
        return guarded(action_failure, [&]() -> HRESULT {
            const ui_tree* tree { nullptr };
            const ui_element* const element { resolve(&tree) };
            uia_surface_host* const host { root_->host() };
            if (element == nullptr || tree == nullptr || host == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 글을 넣는 길은 편집 파이프라인에 이어진 텍스트 칸뿐이다.
            // 그 밖의 값(드롭다운의 고른 라벨 등)은 여전히 읽기 전용이다.
            if ((element->accessibility().role != access_role::edit && element->accessibility().role != access_role::combo_box) || element->text_input().has_value() == false)
                return E_ACCESSDENIED;
            if (const auto snapshot { element->text_input() }; snapshot.has_value() && snapshot->read_only)
                return E_ACCESSDENIED;
            const std::optional<text_input_target> target { host->accessibility_text_target(id_.kind) };
            if (target.has_value() == false)
                return E_ACCESSDENIED;
            // 실행과 같은 거절이다 — 비활성·가둠 뒤·숨은 것에는 쓰지 않는다.
            if (element->enabled() == false || access_reachable(*tree, id_) == false)
                return UIA_E_ELEMENTNOTENABLED;
            const utf_conversion_result<std::u8string> converted { utf16_to_utf8(value != nullptr ? std::wstring_view { value } : std::wstring_view {}) };
            if (converted.value.has_value() == false)
                return E_INVALIDARG;
            // TSF가 확정 글을 넣는 그 길(replace_all)이다 — caret은 새 글의 끝에
            // 선다. 적용은 앱 logic의 `apply_text_edit` 몫이라 쓰기는 비동기다.
            text_edit_request request {};
            request.target = *target;
            request.command = text::text_edit_command::replace_all;
            request.whole_value = true;
            request.offset = converted.value->size();
            request.text = std::move(*converted.value);
            host->accessibility_text_edit(std::move(request));
            return S_OK;
        });
    }

    HRESULT uia_element_provider::FindItemByProperty(IRawElementProviderSimple* const start_after, const PROPERTYID property, const VARIANT value, IRawElementProviderSimple** const result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_element* const element { resolve() };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const access_item_model* const items { element->access_leaf() ? nullptr : element->access_items() };
            if (items == nullptr)
                return UIA_E_INVALIDOPERATION;
            const std::size_t count { items->access_item_count() };

            // 찾기는 `start_after`의 **다음**부터다. 이 container의 항목이 아니면 잘못 준 값이다.
            //  - 이 provider가 만든 요소만 돌아온다 — UIA는 남의 provider를 섞지 않는다 (`Compare`와 같은 가정).
            std::size_t begin { 0 };
            if (start_after != nullptr)
            {
                const auto* const after { static_cast<const uia_element_provider*>(start_after) };
                const std::optional<std::size_t> index { items->access_item_index(after->id_) };
                if (index.has_value() == false)
                    return E_INVALIDARG;
                begin = *index + 1u;
            }

            std::optional<std::size_t> found {};
            switch (property)
            {
            case 0:
                // property 없음은 "다음 항목"이다.
                if (begin < count)
                    found = begin;
                break;
            case UIA_NamePropertyId: {
                if (value.vt != VT_BSTR)
                    return E_INVALIDARG;
                const utf_conversion_result<std::u8string> name { utf16_to_utf8(std::wstring_view { value.bstrVal, SysStringLen(value.bstrVal) }) };
                if (name.value.has_value() == false)
                    return E_INVALIDARG;
                for (std::size_t index = begin; index < count && found.has_value() == false; ++index)
                    if (items->access_item_name(index) == *name.value)
                        found = index;
                break;
            }
            case UIA_SelectionItemIsSelectedPropertyId: {
                if (value.vt != VT_BOOL)
                    return E_INVALIDARG;
                // 골라짐은 모델 전체를 한 번 훑은 색인으로 답한다 — 항목마다 고름을 물으면 고른 수만큼 곱해진다.
                const std::vector<std::size_t> selected { items->access_selected_indices() };
                const auto first_selected { std::lower_bound(selected.begin(), selected.end(), begin) };
                if (value.boolVal != VARIANT_FALSE)
                {
                    if (first_selected != selected.end())
                        found = *first_selected;
                    break;
                }
                auto next_selected { first_selected };
                for (std::size_t index = begin; index < count; ++index)
                {
                    if (next_selected != selected.end() && *next_selected == index)
                    {
                        ++next_selected;
                        continue;
                    }
                    // 제목과 구분 줄은 고름 속성이 없어 '고르지 않음'에도 해당하지 않는다.
                    const auto candidate { items->access_item_probe(index) };
                    if (candidate == nullptr || candidate->accessibility().selected.has_value() == false)
                        continue;
                    found = index;
                    break;
                }
                break;
            }
            case UIA_AutomationIdPropertyId: {
                if (value.vt != VT_BSTR)
                    return E_INVALIDARG;
                const std::optional<ui_element_id> wanted { id_from_automation_id(std::wstring_view { value.bstrVal, SysStringLen(value.bstrVal) }) };
                if (wanted.has_value() == false)
                    break;
                if (const std::optional<std::size_t> index { items->access_item_index(*wanted) }; index.has_value() && *index >= begin)
                    found = index;
                break;
            }
            default:
                // 이 container가 모델로 답할 수 없는 property다 (UIA 규약의 거절).
                return E_INVALIDARG;
            }
            if (found.has_value() == false)
                return S_OK;
            const ui_element_id item { items->access_item_id(*found) };
            const ui_tree* const tree { root_->host()->accessibility_tree() };
            const bool built { tree != nullptr && tree->find(item) != nullptr };
            *result = root_->make_element_provider(item, built ? ui_element_id {} : id_);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::GetItem(const int row, const int column, IRawElementProviderSimple** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_tree* tree {};
            if (resolve(&tree) == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const auto* const table { grid_at(tree, id_).table };
            if (table == nullptr)
                return UIA_E_INVALIDOPERATION;
            if (row < 0 || column < 0 || static_cast<std::size_t>(row) >= table->body().model().size()
                || static_cast<std::size_t>(column) >= table->config().columns.size())
                return E_INVALIDARG;

            const auto& key { table->config().columns[static_cast<std::size_t>(column)].key };
            auto owner { table->body().access_item_id(static_cast<std::size_t>(row)).owner };
            owner += u8'\u001f';
            owner += key;
            *result = root_->make_element_provider({ ui_element_kind::table_cell, std::move(owner) }, id_);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::grid_number(int* result, const bool row, const bool count, const bool span) const
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = 0;
            if ((id_.kind == ui_element_kind::table_cell) == count)
                return UIA_E_INVALIDOPERATION;
            const auto* const host { root_->host() };
            const auto grid { grid_at(host != nullptr ? host->accessibility_tree() : nullptr, id_, container_) };
            if (grid.table == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const auto size { row ? grid.table->body().model().size() : grid.table->config().columns.size() };
            const auto value { count ? size : (row ? grid.row : grid.column) };
            if (value > static_cast<std::size_t>(std::numeric_limits<int>::max()))
                return E_FAIL;
            *result = span ? 1 : static_cast<int>(value);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_RowCount(int* result)
    {
        return grid_number(result, true, true);
    }

    HRESULT uia_element_provider::get_ColumnCount(int* result)
    {
        return grid_number(result, false, true);
    }

    HRESULT uia_element_provider::get_Row(int* result)
    {
        return grid_number(result, true, false);
    }

    HRESULT uia_element_provider::get_Column(int* result)
    {
        return grid_number(result, false, false);
    }

    HRESULT uia_element_provider::get_RowSpan(int* result)
    {
        return grid_number(result, true, false, true);
    }

    HRESULT uia_element_provider::get_ColumnSpan(int* result)
    {
        return grid_number(result, false, false, true);
    }

    HRESULT uia_element_provider::get_ContainingGrid(IRawElementProviderSimple** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            int row {};
            const HRESULT valid { get_Row(&row) };
            if (FAILED(valid))
                return valid;
            *result = root_->make_element_provider(container_);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_RowOrColumnMajor(RowOrColumnMajor* result)
    {
        if (result == nullptr)
            return E_POINTER;
        *result = RowOrColumnMajor_RowMajor;
        int count {};
        return get_RowCount(&count);
    }

    HRESULT uia_element_provider::grid_headers(SAFEARRAY** result, const bool cell, const bool row) const
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            if ((id_.kind == ui_element_kind::table_cell) != cell)
                return UIA_E_INVALIDOPERATION;
            const auto* const host { root_->host() };
            const auto* const tree { host != nullptr ? host->accessibility_tree() : nullptr };
            const auto grid { grid_at(tree, id_, container_) };
            if (grid.table == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 행 머리글은 없는 표다. 열 머리글은 원래의 정렬 단추를 돌려준다.
            const auto& config { grid.table->config() };
            const auto count { row ? 0u : (cell ? 1u : config.columns.size()) };
            std::unique_ptr<SAFEARRAY, decltype(&SafeArrayDestroy)> array {
                SafeArrayCreateVector(VT_UNKNOWN, 0, static_cast<ULONG>(count)), &SafeArrayDestroy
            };
            if (array == nullptr)
                return E_OUTOFMEMORY;
            for (std::size_t index { 0 }; index < count; ++index)
            {
                const auto& key { config.columns[cell ? grid.column : index].key };
                ui_element_id header { ui_element_kind::table_header_cell, config.owner + u8"\u001f" + key };
                if (tree->find(header) == nullptr)
                    return UIA_E_ELEMENTNOTAVAILABLE;
                auto* const provider { root_->make_element_provider(std::move(header)) };
                LONG at { static_cast<LONG>(index) };
                const HRESULT saved { SafeArrayPutElement(array.get(), &at, static_cast<IRawElementProviderSimple*>(provider)) };
                provider->Release();
                if (FAILED(saved))
                    return saved;
            }
            *result = array.release();
            return S_OK;
        });
    }

    HRESULT uia_element_provider::GetRowHeaders(SAFEARRAY** result)
    {
        return grid_headers(result, false, true);
    }

    HRESULT uia_element_provider::GetColumnHeaders(SAFEARRAY** result)
    {
        return grid_headers(result, false, false);
    }

    HRESULT uia_element_provider::GetRowHeaderItems(SAFEARRAY** result)
    {
        return grid_headers(result, true, true);
    }

    HRESULT uia_element_provider::GetColumnHeaderItems(SAFEARRAY** result)
    {
        return grid_headers(result, true, false);
    }

    HRESULT uia_element_provider::Realize()
    {
        return guarded(action_failure, [&]() -> HRESULT {
            const ui_tree* tree { nullptr };
            std::unique_ptr<ui_element> probe {};
            uia_surface_host* const host { root_->host() };
            if (resolve_item(&tree, probe) == nullptr || tree == nullptr || host == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            std::size_t index { 0 };
            const ui_element* const container { item_container(*tree, &index) };
            if (container == nullptr)
                return UIA_E_INVALIDOPERATION;
            // 실행과 같은 거절이다 — 숨은 것·가둠 뒤의 container는 흘리지 않는다.
            if (access_reachable(*tree, container->id()) == false)
                return UIA_E_ELEMENTNOTENABLED;
            std::optional<std::vector<input_action>> actions { container->access_items()->access_realize(index) };
            // 세로 이동이 없는 짧은 표라도 가로로 밀린 열은 들일 수 있다.
            if (actions.has_value() == false && id_.kind == ui_element_kind::table_cell)
            {
                const auto* const row { tree->find(container->access_items()->access_item_id(index)) };
                if (row != nullptr && tree->visible_bounds(*row).has_value())
                    actions.emplace();
            }
            if (actions.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            if (id_.kind == ui_element_kind::table_cell)
            {
                const auto cell { grid_at(tree, id_, container_) };
                if (cell.table == nullptr)
                    return UIA_E_ELEMENTNOTAVAILABLE;
                const auto& table { *cell.table };
                if (cell.column >= table.frozen_columns())
                {
                    const float delta { table_reveal_delta(table.spans()[cell.column], table.scroll_x(), table.frozen_width(), table.viewport_width()) };
                    if (delta != 0.0f)
                    {
                        if (!table.config().scroll_horizontal)
                            return UIA_E_INVALIDOPERATION;
                        actions->push_back(table.config().scroll_horizontal(delta));
                    }
                }
            }
            // 이미 창 안이면 빈 목록이다. "이미 그 상태"는 S_OK다 (`ScrollIntoView`와 같은 규약).
            if (actions->empty() == false)
                host->accessibility_dispatch(std::move(*actions));
            return S_OK;
        });
    }

    std::optional<access_scroll_state> uia_element_provider::scroll_state() const
    {
        const ui_element* const element { resolve() };
        if (element == nullptr)
            return std::nullopt;
        return element->accessibility().scroll;
    }

    namespace {
        // UIA의 칸·쪽 단위를 지금 자리에서 백분율 목표로 옮긴다. 흘리지 않는 축이나 단위가 없으면 그대로 둔다.
        //  - 쪽은 창이 보이는 몫이다: 창이 내용의 v%를 보이면 한 쪽은 흘릴 수 있는 범위의 v / (100 - v)다.
        //  - 칸은 쪽의 10분의 1이다 (막대의 화살표 한 번 — 휠 한 칸에 가깝다).
        [[nodiscard]] std::optional<float> scrolled_percent(const float percent, const float view_size, const ScrollAmount amount) noexcept
        {
            if (amount == ScrollAmount_NoAmount)
                return access_no_scroll;
            if (percent < 0.0f)
                return std::nullopt;
            const float page { view_size >= 100.0f ? 100.0f : std::min(100.0f, view_size * 100.0f / std::max(1.0f, 100.0f - view_size)) };
            float step { 0.0f };
            switch (amount)
            {
            case ScrollAmount_LargeDecrement:
                step = -page;
                break;
            case ScrollAmount_SmallDecrement:
                step = -page / 10.0f;
                break;
            case ScrollAmount_LargeIncrement:
                step = page;
                break;
            case ScrollAmount_SmallIncrement:
                step = page / 10.0f;
                break;
            default:
                return std::nullopt;
            }
            return std::clamp(percent + step, 0.0f, 100.0f);
        }
    }

    HRESULT uia_element_provider::Scroll(const ScrollAmount horizontal, const ScrollAmount vertical)
    {
        return guarded(action_failure, [&]() -> HRESULT {
            const std::optional<access_scroll_state> state { scroll_state() };
            if (state.has_value() == false)
                return resolve() == nullptr ? UIA_E_ELEMENTNOTAVAILABLE : UIA_E_INVALIDOPERATION;
            const std::optional<float> next_horizontal { scrolled_percent(state->horizontal_percent, state->horizontal_view_size, horizontal) };
            const std::optional<float> next_vertical { scrolled_percent(state->vertical_percent, state->vertical_view_size, vertical) };
            // 흘리지 않는 축으로 흘리라는 것은 할 수 없는 일이다 (UIA 규약).
            if (next_horizontal.has_value() == false || next_vertical.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            access_request request { access_command::set_scroll_percent };
            request.horizontal_percent = *next_horizontal;
            request.vertical_percent = *next_vertical;
            return perform(request);
        });
    }

    HRESULT uia_element_provider::SetScrollPercent(const double horizontal, const double vertical)
    {
        return guarded(action_failure, [&]() -> HRESULT {
            const std::optional<access_scroll_state> state { scroll_state() };
            if (state.has_value() == false)
                return resolve() == nullptr ? UIA_E_ELEMENTNOTAVAILABLE : UIA_E_INVALIDOPERATION;
            // `UIA_ScrollPatternNoScroll`(-1)은 그 축을 그대로 두라는 뜻이다. 그 밖의 범위 밖 값은 인자 오류다 (자르지 않는다).
            const auto target = [](const double percent, const float current, float& out) -> HRESULT {
                if (percent == UIA_ScrollPatternNoScroll)
                {
                    out = access_no_scroll;
                    return S_OK;
                }
                if (percent < 0.0 || percent > 100.0)
                    return E_INVALIDARG;
                if (current < 0.0f)
                    return UIA_E_INVALIDOPERATION;
                out = static_cast<float>(percent);
                return S_OK;
            };
            access_request request { access_command::set_scroll_percent };
            if (const HRESULT checked { target(horizontal, state->horizontal_percent, request.horizontal_percent) }; FAILED(checked))
                return checked;
            if (const HRESULT checked { target(vertical, state->vertical_percent, request.vertical_percent) }; FAILED(checked))
                return checked;
            return perform(request);
        });
    }

    HRESULT uia_element_provider::get_HorizontalScrollPercent(double* const result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            const std::optional<access_scroll_state> state { scroll_state() };
            if (state.has_value() == false)
                return UIA_E_ELEMENTNOTAVAILABLE;
            *result = state->horizontal_percent < 0.0f ? UIA_ScrollPatternNoScroll : static_cast<double>(state->horizontal_percent);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_VerticalScrollPercent(double* const result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            const std::optional<access_scroll_state> state { scroll_state() };
            if (state.has_value() == false)
                return UIA_E_ELEMENTNOTAVAILABLE;
            *result = state->vertical_percent < 0.0f ? UIA_ScrollPatternNoScroll : static_cast<double>(state->vertical_percent);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_HorizontalViewSize(double* const result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            const std::optional<access_scroll_state> state { scroll_state() };
            if (state.has_value() == false)
                return UIA_E_ELEMENTNOTAVAILABLE;
            *result = static_cast<double>(state->horizontal_view_size);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_VerticalViewSize(double* const result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            const std::optional<access_scroll_state> state { scroll_state() };
            if (state.has_value() == false)
                return UIA_E_ELEMENTNOTAVAILABLE;
            *result = static_cast<double>(state->vertical_view_size);
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_HorizontallyScrollable(BOOL* const result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            const std::optional<access_scroll_state> state { scroll_state() };
            if (state.has_value() == false)
                return UIA_E_ELEMENTNOTAVAILABLE;
            *result = state->horizontal_percent >= 0.0f ? TRUE : FALSE;
            return S_OK;
        });
    }

    HRESULT uia_element_provider::get_VerticallyScrollable(BOOL* const result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            const std::optional<access_scroll_state> state { scroll_state() };
            if (state.has_value() == false)
                return UIA_E_ELEMENTNOTAVAILABLE;
            *result = state->vertical_percent >= 0.0f ? TRUE : FALSE;
            return S_OK;
        });
    }

    // --- uia_text_range_provider ---

    namespace {
        // 요소 provider의 resolve와 같은 걸음이다 — 지금 tree에서 다시 찾는다.
        [[nodiscard]] const ui_element* resolve_text_element(uia_root_provider& root, const ui_element_id& id)
        {
            const uia_surface_host* const host { root.host() };
            if (host == nullptr)
                return nullptr;
            const ui_tree* const tree { host->accessibility_tree() };
            if (tree == nullptr)
                return nullptr;
            return tree->access_contains(id) ? tree->find(id) : nullptr;
        }

        // 문자 아닌 단위를 이 저장소가 아는 단위로 모은다. 모르는 단위는 다음 큰 단위로 물러선다 (UIA의 규칙):
        // 서식·낱말은 줄로, 쪽은 문서로 간다.
        enum class text_unit_kind
        {
            line,
            paragraph,
            document,
        };

        [[nodiscard]] text_unit_kind text_unit_of(const TextUnit unit) noexcept
        {
            switch (unit)
            {
            case TextUnit_Format:
            case TextUnit_Word:
            case TextUnit_Line:
                return text_unit_kind::line;
            case TextUnit_Paragraph:
                return text_unit_kind::paragraph;
            default:
                return text_unit_kind::document;
            }
        }

        // 그 단위가 시작하는 offset이다 (첫 값은 0, 오름차순).
        //  - 줄은 요소가 답한다 — 넘겨 접은 화면 줄을 아는 것은 칸뿐이다. 답이 없으면 문서가 한 줄이다.
        //  - 문단은 줄 바꿈 뒤에서 시작한다. 한 줄 칸에는 줄 바꿈이 없어 문서 하나다.
        [[nodiscard]] std::vector<std::size_t> text_unit_starts(const ui_element& element, const std::u8string_view text, const text_unit_kind unit)
        {
            std::vector<std::size_t> starts { 0 };
            if (unit == text_unit_kind::line)
            {
                for (const std::size_t start : element.text_line_starts())
                    if (start > starts.back() && start <= text.size())
                        starts.push_back(start);
            }
            else if (unit == text_unit_kind::paragraph)
            {
                for (auto newline { text.find_first_of(u8"\r\n") }; newline != std::u8string_view::npos;
                    newline = text.find_first_of(u8"\r\n", starts.back()))
                    starts.push_back(after_line_break(text, newline));
            }
            return starts;
        }

        // offset을 품은 단위의 차례다. 단위가 시작하는 자리는 그 단위의 것이다.
        [[nodiscard]] std::size_t enclosing_text_unit(const std::vector<std::size_t>& starts, const std::size_t offset) noexcept
        {
            return static_cast<std::size_t>(std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin()) - 1u;
        }

        [[nodiscard]] std::size_t text_unit_end(const std::vector<std::size_t>& starts, const std::size_t index, const std::u8string_view text) noexcept
        {
            return index + 1u < starts.size() ? starts[index + 1u] : text.size();
        }
    }

    uia_text_range_provider::uia_text_range_provider(uia_root_provider& root, ui_element_id id, const std::size_t begin, const std::size_t end) noexcept
        : root_ { &root }
        , id_ { std::move(id) }
        , begin_ { begin }
        , end_ { end }
    {
        root_->AddRef();
    }

    uia_text_range_provider::~uia_text_range_provider()
    {
        root_->Release();
    }

    std::size_t uia_text_range_provider::begin_offset() const noexcept
    {
        return begin_;
    }

    std::size_t uia_text_range_provider::end_offset() const noexcept
    {
        return end_;
    }

    HRESULT uia_text_range_provider::QueryInterface(REFIID riid, void** object)
    {
        if (object == nullptr)
            return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(ITextRangeProvider))
            *object = static_cast<ITextRangeProvider*>(this);
        else
        {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    ULONG uia_text_range_provider::AddRef()
    {
        return ++references_;
    }

    ULONG uia_text_range_provider::Release()
    {
        const ULONG remaining { --references_ };
        if (remaining == 0)
            delete this;
        return remaining;
    }

    HRESULT uia_text_range_provider::Clone(ITextRangeProvider** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = new uia_text_range_provider { *root_, id_, begin_, end_ };
            return S_OK;
        });
    }

    HRESULT uia_text_range_provider::Compare(ITextRangeProvider* other, BOOL* result)
    {
        if (other == nullptr || result == nullptr)
            return E_POINTER;
        // 이 provider가 만든 구간만 돌아온다 — UIA는 남의 구간을 섞지 않는다.
        const auto* const range { static_cast<uia_text_range_provider*>(other) };
        *result = range->id_ == id_ && range->begin_ == begin_ && range->end_ == end_ ? TRUE : FALSE;
        return S_OK;
    }

    HRESULT uia_text_range_provider::CompareEndpoints(const TextPatternRangeEndpoint endpoint, ITextRangeProvider* other, const TextPatternRangeEndpoint other_endpoint, int* result)
    {
        if (other == nullptr || result == nullptr)
            return E_POINTER;
        const auto* const range { static_cast<uia_text_range_provider*>(other) };
        const std::size_t ours { endpoint == TextPatternRangeEndpoint_Start ? begin_ : end_ };
        const std::size_t theirs { other_endpoint == TextPatternRangeEndpoint_Start ? range->begin_ : range->end_ };
        *result = ours < theirs ? -1 : (ours > theirs ? 1 : 0);
        return S_OK;
    }

    HRESULT uia_text_range_provider::ExpandToEnclosingUnit(const TextUnit unit)
    {
        return guarded([&]() -> HRESULT {
            const ui_element* const element { resolve_text_element(*root_, id_) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const std::optional<access_text_document> document { text_document_of(*element) };
            if (document.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            const std::u8string_view text { document->text };
            begin_ = text::text_edit_clamp_offset(text, begin_);
            if (unit == TextUnit_Character)
            {
                end_ = step_character_forward(text, begin_);
                return S_OK;
            }
            // 줄·문단은 그것을 품은 단위로, 문서는 문서 전체로 넓힌다. 한 줄 칸은 줄·문단도 곧 문서다.
            const std::vector<std::size_t> starts { text_unit_starts(*element, text, text_unit_of(unit)) };
            const std::size_t index { enclosing_text_unit(starts, begin_) };
            begin_ = starts[index];
            end_ = text_unit_end(starts, index, text);
            return S_OK;
        });
    }

    HRESULT uia_text_range_provider::FindAttribute(const TEXTATTRIBUTEID attribute, const VARIANT value, const BOOL backward, ITextRangeProvider** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            // 서식 속성 셋만 갈린다. 다른 속성은 문서 전체가 한 값이라 찾을 범위가 없다.
            const std::optional<access_text_attribute> kind { text_attribute_of(attribute) };
            if (kind.has_value() == false)
                return S_OK;
            const std::optional<bool> wanted { wanted_attribute(*kind, value) };
            if (wanted.has_value() == false)
                return S_OK;
            const ui_element* const element { resolve_text_element(*root_, id_) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const std::optional<access_text_document> document { text_document_of(*element) };
            if (document.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            // 조합 중에는 구간이 문서와 맞지 않아 서식을 답하지 않는다.
            if (document->composing)
                return S_OK;
            const std::u8string_view text { document->text };
            const std::size_t begin { text::text_edit_clamp_offset(text, begin_) };
            const std::size_t end { std::max(begin, text::text_edit_clamp_offset(text, end_)) };
            const std::vector<attribute_piece> pieces { attribute_pieces(document->spans, *kind, begin, end) };
            const auto matches = [&wanted](const attribute_piece& piece) { return piece.on == *wanted; };
            const auto found { backward != FALSE ? std::find_if(pieces.rbegin(), pieces.rend(), matches).base() : std::find_if(pieces.begin(), pieces.end(), matches) };
            if (backward != FALSE ? found == pieces.begin() : found == pieces.end())
                return S_OK;
            const attribute_piece& piece { backward != FALSE ? *(found - 1) : *found };
            *result = new uia_text_range_provider { *root_, id_, piece.begin, piece.end };
            return S_OK;
        });
    }

    HRESULT uia_text_range_provider::FindText(const BSTR text, const BOOL backward, const BOOL ignore_case, ITextRangeProvider** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_element* const element { resolve_text_element(*root_, id_) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const std::optional<access_text_document> document { text_document_of(*element) };
            if (document.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            const utf_conversion_result<std::u8string> needle {
                utf16_to_utf8(text != nullptr ? std::wstring_view { text, SysStringLen(text) } : std::wstring_view {}),
            };
            if (needle.value.has_value() == false || needle.value->empty())
                return E_INVALIDARG;

            const std::u8string_view whole { document->text };
            const std::size_t begin { text::text_edit_clamp_offset(whole, begin_) };
            const std::size_t end { std::max(begin, text::text_edit_clamp_offset(whole, end_)) };
            const std::u8string_view haystack { whole.substr(begin, end - begin) };
            const std::u8string& wanted { *needle.value };
            // 대소문자를 가리지 않으면 공용 접기로 찾는다. 찾은 자리는 원문 구간이다 — 접기가 바이트 길이를
            // 바꿔도(ſ → s) 원문을 고른다 (case-fold-design.md).
            if (ignore_case != FALSE)
            {
                const std::optional<text::folded_match> found { text::find_folded(haystack, wanted, backward != FALSE) };
                if (found.has_value() == false)
                    return S_OK;
                *result = new uia_text_range_provider { *root_, id_, begin + found->begin, begin + found->end };
                return S_OK;
            }
            const std::size_t found { backward != FALSE ? haystack.rfind(wanted) : haystack.find(wanted) };
            if (found == std::u8string::npos)
                return S_OK;
            *result = new uia_text_range_provider { *root_, id_, begin + found, begin + found + wanted.size() };
            return S_OK;
        });
    }

    HRESULT uia_text_range_provider::GetAttributeValue(const TEXTATTRIBUTEID attribute, VARIANT* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            result->vt = VT_EMPTY;
            if (attribute == UIA_IsReadOnlyAttributeId)
            {
                const uia_surface_host* const host { root_->host() };
                result->vt = VT_BOOL;
                const ui_element* const element { resolve_text_element(*root_, id_) };
                const auto snapshot { element != nullptr ? element->text_input() : std::nullopt };
                result->boolVal = snapshot.has_value() && snapshot->read_only == false && host != nullptr && host->accessibility_text_target(id_.kind).has_value() ? VARIANT_FALSE : VARIANT_TRUE;
                return S_OK;
            }
            // 굵기·기울임·밑줄은 칸이 그리는 구간에서 답한다. 범위 안에서 값이 갈리면 섞였다는 예약 값이다.
            if (const std::optional<access_text_attribute> kind { text_attribute_of(attribute) }; kind.has_value())
            {
                const ui_element* const element { resolve_text_element(*root_, id_) };
                const std::optional<access_text_document> document { element != nullptr ? text_document_of(*element) : std::nullopt };
                // 조합 중의 문서는 구간과 offset이 맞지 않는다. 아래의 지원하지 않는다는 예약 값으로 답한다.
                if (document.has_value() && document->composing == false)
                {
                    const std::u8string_view text { document->text };
                    std::size_t begin { text::text_edit_clamp_offset(text, begin_) };
                    std::size_t end { std::max(begin, text::text_edit_clamp_offset(text, end_)) };
                    // 빈 범위는 그 자리 뒤 글자의 값이다. 글 끝이면 앞 글자의 값이다.
                    if (begin == end)
                    {
                        if (end < text.size())
                            end = step_character_forward(text, begin);
                        else
                            begin = step_character_backward(text, begin);
                    }
                    const std::vector<attribute_piece> pieces { attribute_pieces(document->spans, *kind, begin, end) };
                    if (pieces.size() > 1)
                    {
                        IUnknown* mixed { nullptr };
                        if (FAILED(UiaGetReservedMixedAttributeValue(&mixed)))
                            return E_FAIL;
                        result->vt = VT_UNKNOWN;
                        result->punkVal = mixed;
                        return S_OK;
                    }
                    *result = attribute_variant(*kind, pieces.empty() == false && pieces.front().on);
                    return S_OK;
                }
            }
            // 그 밖의 속성은 지원하지 않는다는 예약 값이다.
            IUnknown* not_supported { nullptr };
            if (FAILED(UiaGetReservedNotSupportedValue(&not_supported)))
                return E_FAIL;
            result->vt = VT_UNKNOWN;
            result->punkVal = not_supported;
            return S_OK;
        });
    }

    HRESULT uia_text_range_provider::GetBoundingRectangles(SAFEARRAY** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_element* const element { resolve_text_element(*root_, id_) };
            const uia_surface_host* const host { root_->host() };
            if (element == nullptr || host == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const std::optional<access_text_document> document { text_document_of(*element) };
            if (document.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            const std::u8string_view text { document->text };
            const std::size_t begin { text::text_edit_clamp_offset(text, begin_) };
            const std::size_t end { std::max(begin, text::text_edit_clamp_offset(text, end_)) };
            const std::optional<RECT> rect { host->accessibility_text_span(id_, text, document->caret, begin, end) };
            if (rect.has_value() == false)
            {
                // 아직 배치를 모른다 — 빈 목록이 UIA의 답이다.
                *result = SafeArrayCreateVector(VT_R8, 0, 0);
                return *result != nullptr ? S_OK : E_OUTOFMEMORY;
            }
            SAFEARRAY* const array { SafeArrayCreateVector(VT_R8, 0, 4) };
            if (array == nullptr)
                return E_OUTOFMEMORY;
            const double values[4] {
                static_cast<double>(rect->left),
                static_cast<double>(rect->top),
                static_cast<double>(rect->right - rect->left),
                static_cast<double>(rect->bottom - rect->top),
            };
            for (LONG index = 0; index < 4; ++index)
            {
                double value { values[index] };
                if (FAILED(SafeArrayPutElement(array, &index, &value)))
                {
                    static_cast<void>(SafeArrayDestroy(array));
                    return E_FAIL;
                }
            }
            *result = array;
            return S_OK;
        });
    }

    HRESULT uia_text_range_provider::GetEnclosingElement(IRawElementProviderSimple** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            if (resolve_text_element(*root_, id_) == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            *result = root_->make_element_provider(id_);
            return S_OK;
        });
    }

    HRESULT uia_text_range_provider::GetText(const int maximum_length, BSTR* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            const ui_element* const element { resolve_text_element(*root_, id_) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const std::optional<access_text_document> document { text_document_of(*element) };
            if (document.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            const std::u8string_view text { document->text };
            const std::size_t begin { text::text_edit_clamp_offset(text, begin_) };
            const std::size_t end { std::max(begin, text::text_edit_clamp_offset(text, end_)) };
            const utf_conversion_result<std::wstring> converted { utf8_to_utf16(text.substr(begin, end - begin)) };
            if (converted.value.has_value() == false)
                return E_FAIL;
            std::wstring wide { std::move(*converted.value) };
            if (maximum_length >= 0 && wide.size() > static_cast<std::size_t>(maximum_length))
            {
                wide.resize(static_cast<std::size_t>(maximum_length));
                // surrogate 쌍의 앞쪽만 남기지 않는다 — 반쪽 문자는 문자가 아니다.
                if (wide.empty() == false && wide.back() >= 0xD800 && wide.back() <= 0xDBFF)
                    wide.pop_back();
            }
            *result = SysAllocStringLen(wide.data(), static_cast<UINT>(wide.size()));
            return *result != nullptr ? S_OK : E_OUTOFMEMORY;
        });
    }

    HRESULT uia_text_range_provider::Move(const TextUnit unit, const int count, int* moved)
    {
        return guarded([&]() -> HRESULT {
            if (moved == nullptr)
                return E_POINTER;
            *moved = 0;
            const ui_element* const element { resolve_text_element(*root_, id_) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const std::optional<access_text_document> document { text_document_of(*element) };
            if (document.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            const std::u8string_view text { document->text };
            std::size_t position { text::text_edit_clamp_offset(text, begin_) };
            const bool degenerate { position == text::text_edit_clamp_offset(text, end_) };
            if (unit != TextUnit_Character)
            {
                // 품은 단위의 처음에서 단위만큼 옮기고 그 단위로 넓힌다 (빈 구간은 빈 채로 둔다).
                //  - 뒤로 옮길 때 단위 가운데에 있었으면 그 단위의 처음까지가 한 걸음이다.
                //  - 문서는 하나뿐이라 옮길 곳이 없다.
                const std::vector<std::size_t> starts { text_unit_starts(*element, text, text_unit_of(unit)) };
                std::size_t index { enclosing_text_unit(starts, position) };
                int steps { 0 };
                if (count > 0)
                    while (steps < count && index + 1u < starts.size())
                    {
                        ++index;
                        ++steps;
                    }
                else if (count < 0)
                {
                    if (position > starts[index])
                        ++steps;
                    while (steps < -count && index > 0)
                    {
                        --index;
                        ++steps;
                    }
                }
                begin_ = starts[index];
                end_ = degenerate ? begin_ : text_unit_end(starts, index, text);
                *moved = count >= 0 ? steps : -steps;
                return S_OK;
            }
            int steps { 0 };
            while (steps < (count >= 0 ? count : -count))
            {
                const std::size_t next { count >= 0 ? step_character_forward(text, position) : step_character_backward(text, position) };
                if (next == position)
                    break;
                position = next;
                ++steps;
            }
            begin_ = position;
            end_ = degenerate ? position : step_character_forward(text, position);
            *moved = count >= 0 ? steps : -steps;
            return S_OK;
        });
    }

    HRESULT uia_text_range_provider::MoveEndpointByUnit(const TextPatternRangeEndpoint endpoint, const TextUnit unit, const int count, int* moved)
    {
        return guarded([&]() -> HRESULT {
            if (moved == nullptr)
                return E_POINTER;
            *moved = 0;
            const ui_element* const element { resolve_text_element(*root_, id_) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const std::optional<access_text_document> document { text_document_of(*element) };
            if (document.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            const std::u8string_view text { document->text };
            std::size_t position { text::text_edit_clamp_offset(text, endpoint == TextPatternRangeEndpoint_Start ? begin_ : end_) };
            if (unit == TextUnit_Character)
            {
                int steps { 0 };
                while (steps < (count >= 0 ? count : -count))
                {
                    const std::size_t next { count >= 0 ? step_character_forward(text, position) : step_character_backward(text, position) };
                    if (next == position)
                        break;
                    position = next;
                    ++steps;
                }
                *moved = count >= 0 ? steps : -steps;
            }
            else if (count != 0)
            {
                // 단위의 경계(시작들과 문서의 끝)를 하나씩 넘는다. 문서 단위의 경계는 처음과 끝뿐이다.
                std::vector<std::size_t> boundaries { text_unit_starts(*element, text, text_unit_of(unit)) };
                if (boundaries.back() != text.size())
                    boundaries.push_back(text.size());
                int steps { 0 };
                while (steps < (count >= 0 ? count : -count))
                {
                    const auto after { std::upper_bound(boundaries.begin(), boundaries.end(), position) };
                    const auto before { std::lower_bound(boundaries.begin(), boundaries.end(), position) };
                    if (count > 0 ? after == boundaries.end() : before == boundaries.begin())
                        break;
                    position = count > 0 ? *after : *(before - 1);
                    ++steps;
                }
                *moved = count >= 0 ? steps : -steps;
            }
            if (endpoint == TextPatternRangeEndpoint_Start)
            {
                begin_ = position;
                if (end_ < begin_)
                    end_ = begin_;
            }
            else
            {
                end_ = position;
                if (begin_ > end_)
                    begin_ = end_;
            }
            return S_OK;
        });
    }

    HRESULT uia_text_range_provider::MoveEndpointByRange(const TextPatternRangeEndpoint endpoint, ITextRangeProvider* other, const TextPatternRangeEndpoint other_endpoint)
    {
        if (other == nullptr)
            return E_POINTER;
        const auto* const range { static_cast<uia_text_range_provider*>(other) };
        const std::size_t position { other_endpoint == TextPatternRangeEndpoint_Start ? range->begin_ : range->end_ };
        if (endpoint == TextPatternRangeEndpoint_Start)
        {
            begin_ = position;
            if (end_ < begin_)
                end_ = begin_;
        }
        else
        {
            end_ = position;
            if (begin_ > end_)
                begin_ = end_;
        }
        return S_OK;
    }

    HRESULT uia_text_range_provider::Select()
    {
        return guarded(action_failure, [&]() -> HRESULT {
            uia_surface_host* const host { root_->host() };
            const ui_element* const element { resolve_text_element(*root_, id_) };
            if (element == nullptr || host == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            const ui_tree* const tree { host->accessibility_tree() };
            const std::optional<access_text_document> document { text_document_of(*element) };
            if (document.has_value() == false || tree == nullptr)
                return UIA_E_INVALIDOPERATION;
            const std::optional<text_input_target> target { host->accessibility_text_target(id_.kind) };
            if (target.has_value() == false)
                return UIA_E_INVALIDOPERATION;
            if (element->enabled() == false || access_reachable(*tree, id_) == false)
                return UIA_E_ELEMENTNOTENABLED;

            const std::u8string_view text { document->text };
            const std::size_t begin { text::text_edit_clamp_offset(text, begin_) };
            const std::size_t end { std::max(begin, text::text_edit_clamp_offset(text, end_)) };
            // TSF·포인터와 같은 편집 파이프라인이다 — anchor를 두고(place_caret)
            // 끝까지 늘린다(extend). 적용은 앱 logic의 몫이라 쓰기는 비동기다.
            text_edit_request anchor {};
            anchor.target = *target;
            anchor.command = text::text_edit_command::place_caret;
            anchor.offset = begin;
            host->accessibility_text_edit(std::move(anchor));
            if (end != begin)
            {
                text_edit_request extend {};
                extend.target = *target;
                extend.command = text::text_edit_command::place_caret;
                extend.extend = true;
                extend.offset = end;
                host->accessibility_text_edit(std::move(extend));
            }
            return S_OK;
        });
    }

    HRESULT uia_text_range_provider::AddToSelection()
    {
        // 텍스트 선택은 하나뿐이다 (`get_SupportedTextSelection`).
        return UIA_E_INVALIDOPERATION;
    }

    HRESULT uia_text_range_provider::RemoveFromSelection()
    {
        return UIA_E_INVALIDOPERATION;
    }

    HRESULT uia_text_range_provider::ScrollIntoView(const BOOL align_to_top)
    {
        static_cast<void>(align_to_top);
        return guarded(action_failure, [&]() -> HRESULT {
            if (resolve_text_element(*root_, id_) == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            // 한 줄 칸은 caret이 선 자리를 편집이 스스로 드러낸다 — 따로 흘릴 것이
            // 없다.
            return S_OK;
        });
    }

    HRESULT uia_text_range_provider::GetChildren(SAFEARRAY** result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            // 텍스트 안에 담긴 요소가 없다.
            *result = SafeArrayCreateVector(VT_UNKNOWN, 0, 0);
            return *result != nullptr ? S_OK : E_OUTOFMEMORY;
        });
    }

    HRESULT uia_element_provider::get_Value(BSTR* result)
    {
        return guarded([&]() -> HRESULT {
            if (result == nullptr)
                return E_POINTER;
            *result = nullptr;
            std::unique_ptr<ui_element> probe {};
            const ui_element* const element { resolve_value(probe) };
            if (element == nullptr)
                return UIA_E_ELEMENTNOTAVAILABLE;
            *result = bstr_from_utf8(element->accessibility().value);
            return S_OK;
        });
    }
}

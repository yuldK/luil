#pragma once

#include "android/android_text_input.h"
#include "android/java_vm.h"
#include "host/webview_layout.h"
#include "luil/app/file_dialog.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/webview_element.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace luil::android {
    using bridge_data = nlohmann::json;

    [[nodiscard]] inline std::string bridge_text(const std::u8string_view value)
    {
        return { value.begin(), value.end() };
    }

    [[nodiscard]] inline std::u8string bridge_text(const std::string& value)
    {
        return { value.begin(), value.end() };
    }

    // 소유권은 Activity에 있다. 네이티브 포인터를 Java에 남기지 않고 복제한 eventfd로
    // UI thread를 깨운 뒤 이곳에서 결과를 꺼낸다. 기본 GameActivity는 계속 사용할 수 있다.
    class android_view_bridge final
    {
    public:
        void connect(JNIEnv* const env, const jobject activity, const int fd)
        {
            if (env == nullptr)
                return;
            const jni_local_frame locals { *env };
            if (locals.pushed() == false)
                return;
            const auto type { env->GetObjectClass(activity) };
            if (jni_failed(*env) || type == nullptr)
                return;
            const auto connect_method { env->GetMethodID(type, "luilConnect", "(I)Z") };
            if (jni_failed(*env) || connect_method == nullptr)
                return;
            present_ = env->GetMethodID(type, "luilPresent", "(Ljava/lang/String;Z)V");
            if (jni_failed(*env) || present_ == nullptr)
                return;
            poll_ = env->GetMethodID(type, "luilPoll", "()Ljava/lang/String;");
            if (jni_failed(*env) || poll_ == nullptr)
                return;
            const auto connected { env->CallBooleanMethod(activity, connect_method, static_cast<jint>(fd)) };
            if (jni_failed(*env) || connected == JNI_FALSE)
                return;
            env_ = env;
            activity_ = activity;
        }

        [[nodiscard]] bool connected() const noexcept
        {
            return env_ != nullptr;
        }

        [[nodiscard]] bool present(const bridge_data& data, const bool frame = false)
        {
            if (connected() == false)
                return false;
            // ASCII JSON이라 JNI의 modified UTF-8에서도 NUL과 보조 평면 글자를 보존한다.
            std::string encoded { data.dump(-1, ' ', true, bridge_data::error_handler_t::replace) };
            if (frame && previous_ == encoded)
                return true;
            const jni_local_frame locals { *env_ };
            if (locals.pushed() == false)
                return false;
            const jstring json { env_->NewStringUTF(encoded.c_str()) };
            if (jni_failed(*env_) || json == nullptr)
                return false;
            env_->CallVoidMethod(activity_, present_, json, frame ? JNI_TRUE : JNI_FALSE);
            if (jni_failed(*env_))
                return false;
            if (frame)
                previous_ = std::move(encoded);
            return true;
        }

        [[nodiscard]] bridge_data poll()
        {
            if (connected() == false)
                return {};
            const jni_local_frame locals { *env_ };
            if (locals.pushed() == false)
                return {};
            const auto result { static_cast<jstring>(env_->CallObjectMethod(activity_, poll_)) };
            if (jni_failed(*env_) || result == nullptr)
                return {};
            const char* const encoded { env_->GetStringUTFChars(result, nullptr) };
            if (jni_failed(*env_) || encoded == nullptr)
                return {};
            const std::u8string text { utf8_from_modified_utf8(encoded) };
            env_->ReleaseStringUTFChars(result, encoded);
            return bridge_data::parse(bridge_text(text), nullptr, false);
        }

        [[nodiscard]] bool pick(const file_dialog_request& request)
        {
            auto extensions { bridge_data::array() };
            for (const auto& filter : request.filters)
                for (const auto& extension : filter.extensions)
                    extensions.push_back(bridge_text(extension));
            return present({
                { "type", "pick" },
                { "id", std::to_string(request.id) },
                { "folder", request.kind == file_dialog_kind::folder },
                { "save", request.kind == file_dialog_kind::save },
                { "multiple", request.kind == file_dialog_kind::open_multiple },
                { "name", bridge_text(request.default_name) },
                { "initial", bridge_text(request.initial_folder) },
                { "extensions", std::move(extensions) },
            });
        }

    private:
        JNIEnv* env_ { nullptr };
        jobject activity_ { nullptr };
        jmethodID present_ { nullptr };
        jmethodID poll_ { nullptr };
        std::string previous_ {};
    };

    [[nodiscard]] inline const char* android_widget_class(const access_role role)
    {
        switch (role)
        {
        case access_role::button:
            return "android.widget.Button";
        case access_role::edit:
            return "android.widget.EditText";
        case access_role::radio_button:
            return "android.widget.RadioButton";
        case access_role::check_box:
            return "android.widget.CheckBox";
        case access_role::toggle_switch:
            return "android.widget.Switch";
        case access_role::list:
        case access_role::tree:
            return "android.widget.ListView";
        case access_role::table:
            return "android.widget.GridView";
        case access_role::slider:
            return "android.widget.SeekBar";
        default:
            return "android.widget.TextView";
        }
    }

    [[nodiscard]] inline std::string access_key_for(const ui_element_id& id)
    {
        return std::to_string(static_cast<int>(id.kind)) + ":" + bridge_text(id.owner);
    }

    // 화면 밖의 가상 행은 만들지 않는다. 목록의 스크롤 동작이 다음 화면을 지으면 새 행을 게시한다.
    inline void append_android_nodes(bridge_data& nodes, const ui_tree& tree, const std::u8string& surface
        , const float left, const float top, const interaction_snapshot& interaction)
    {
        const access_snapshot snapshot { make_access_snapshot(tree) };
        for (const auto& item : snapshot.entries)
        {
            const ui_element* const element { tree.find(item.id) };
            if (element == nullptr || access_reachable(tree, item.id) == false)
                continue;
            const auto box { tree.visible_bounds(*element) };
            if (box.has_value() == false || box->width <= 0 || box->height <= 0)
                continue;
            const auto& info { item.info };
            const auto input { element->text_input() };
            const bool secret { info.secret || (input && input->secret) };
            const bool clickable { element->focusable() || info.selected || info.checked || info.expanded
                || info.role == access_role::button || info.role == access_role::link || info.role == access_role::menu_item
            };
            bridge_data node {
                { "key", access_key_for(item.id) }, { "parent", access_key_for(item.parent) },
                { "surface", bridge_text(surface) }, { "kind", static_cast<int>(item.id.kind) }, { "owner", bridge_text(item.id.owner) },
                { "x", std::floor(box->x + left) }, { "y", std::floor(box->y + top) },
                { "right", std::ceil(box->x + left + box->width) }, { "bottom", std::ceil(box->y + top + box->height) },
                { "class", android_widget_class(info.role) }, { "name", bridge_text(info.name) },
                { "enabled", info.enabled && element->enabled() }, { "focusable", element->focusable() },
                { "focused", interaction.focused == item.id || interaction.focused_input == item.id },
                { "secret", secret }, { "value", secret ? std::string {} : bridge_text(info.value) },
                { "checked", info.checked.value_or(false) }, { "checkable", info.checked.has_value() },
                { "selected", info.selected.value_or(false) }, { "selectable", info.selected.has_value() },
                { "scroll", (info.scroll && info.scroll->vertical_percent >= 0) || element->access_items() != nullptr },
                { "invalid", info.invalid }, { "error", bridge_text(info.error) },
                { "click", clickable },
            };
            if (input)
            {
                node["edit"] = input->read_only == false;
                if (secret == false)
                {
                    node["value"] = bridge_text(input->text);
                    node["start"] = utf16_offset_from_utf8(input->text, input->anchor);
                    node["end"] = utf16_offset_from_utf8(input->text, input->caret);
                }
            }
            nodes.push_back(std::move(node));
        }
    }

    inline void append_android_webview(bridge_data& views, const ui_webview& want, const ui_tree& tree
        , const int left, const int top, const int width, const int height, const bool covered, const ui_element_id& focus)
    {
        if (want.id.empty() || want.anchor.empty() == false)
            return;
        const ui_element_id id { ui_element_kind::webview, want.id };
        const auto* const element { dynamic_cast<const webview_element*>(tree.find(id)) };
        auto visible { element != nullptr ? tree.visible_bounds(*element) : std::nullopt };
        bool hidden { covered || !visible };
        if (visible)
        {
            constexpr std::array<std::pair<float, float>, 5> points {
                std::pair { 0.5f, 0.5f }, std::pair { 0.0f, 0.0f }, std::pair { 0.0f, 1.0f },
                std::pair { 1.0f, 0.0f }, std::pair { 1.0f, 1.0f },
            };
            for (const auto& [x, y] : points)
            {
                if (tree.hit_test(visible->x + x * std::max(0.0f, visible->width - 1.0f)
                    , visible->y + y * std::max(0.0f, visible->height - 1.0f)) != element)
                    hidden = true;
            }
            visible->x += static_cast<float>(left);
            visible->y += static_cast<float>(top);
        }
        // Android SurfaceView 앞에 세운 웹뷰는 가린 부분을 통과시킬 수 없어 가려진 동안 감춘다.
        const auto layout { plan_webview_layout(visible, width, height, hidden, element ? element->scale() : 1.0f, webview_layer::overlay) };
        auto schemes { bridge_data::array() };
        for (const auto& scheme : want.policy.allowed_schemes)
            schemes.push_back(bridge_text(scheme));
        views.push_back({
            { "id", bridge_text(want.id) }, { "x", layout.x }, { "y", layout.y },
            { "width", layout.width }, { "height", layout.height }, { "visible", layout.visible() },
            { "focus", focus == id }, { "script", want.policy.script_enabled }, { "schemes", std::move(schemes) },
            { "zoom", want.policy.pinch_zoom_enabled }, { "menus", want.policy.default_context_menus_enabled },
            { "limit", want.policy.maximum_events_per_second },
            { "isolated", !want.user_data_folder.empty() }, { "presentation", want.report_presentation },
            { "revision", std::to_string(want.navigate_revision) }, { "url", bridge_text(want.navigate_url) },
            { "post", std::to_string(want.post_revision) }, { "message", bridge_text(want.post_message) },
        });
    }
}

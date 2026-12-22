#include "android/notification_intent.h"

#include "android/android_text_input.h"
#include "android/java_vm.h"

#include <optional>
#include <string>
#include <utility>

namespace luil::android {
    namespace {
        // `Intent.FLAG_ACTIVITY_SINGLE_TOP`이다.
        constexpr jint flag_activity_single_top { 0x20000000 };

        [[nodiscard]] std::optional<std::u8string> read_tag(JNIEnv& env, const jobject posted, const jclass posted_type)
        {
            const jmethodID get_tag { env.GetMethodID(posted_type, "getTag", "()Ljava/lang/String;") };
            if (jni_failed(env) || get_tag == nullptr)
                return std::nullopt;
            const auto tag { static_cast<jstring>(env.CallObjectMethod(posted, get_tag)) };
            if (jni_failed(env) || tag == nullptr)
                return std::nullopt;
            const char* const characters { env.GetStringUTFChars(tag, nullptr) };
            if (jni_failed(env) || characters == nullptr)
                return std::nullopt;
            std::u8string id { utf8_from_modified_utf8(characters) };
            env.ReleaseStringUTFChars(tag, characters);
            return id;
        }

        [[nodiscard]] jint read_request_code(JNIEnv& env, const jobject posted, const jclass posted_type, const jstring name, const jint fallback)
        {
            const jmethodID get_notification { env.GetMethodID(posted_type, "getNotification", "()Landroid/app/Notification;") };
            if (jni_failed(env) || get_notification == nullptr)
                return fallback;
            const jobject notification { env.CallObjectMethod(posted, get_notification) };
            if (jni_failed(env) || notification == nullptr)
                return fallback;
            const jclass notification_type { env.GetObjectClass(notification) };
            const jfieldID extras_field { env.GetFieldID(notification_type, "extras", "Landroid/os/Bundle;") };
            if (jni_failed(env) || extras_field == nullptr)
                return fallback;
            const jobject extras { env.GetObjectField(notification, extras_field) };
            if (extras == nullptr)
                return fallback;
            const jclass bundle_type { env.GetObjectClass(extras) };
            const jmethodID get_int { env.GetMethodID(bundle_type, "getInt", "(Ljava/lang/String;I)I") };
            if (jni_failed(env) || get_int == nullptr)
                return fallback;
            const jint code { env.CallIntMethod(extras, get_int, name, fallback) };
            return jni_failed(env) ? fallback : code;
        }
    }

    bool reuse_running_activity(JNIEnv& env, const jobject intent)
    {
        if (intent == nullptr)
            return false;
        const jni_local_frame frame { env };
        if (frame.pushed() == false)
            return false;
        const jclass intent_type { env.GetObjectClass(intent) };
        const jmethodID set_package { env.GetMethodID(intent_type, "setPackage", "(Ljava/lang/String;)Landroid/content/Intent;") };
        if (jni_failed(env) || set_package == nullptr)
            return false;
        const jobject unpackaged { env.CallObjectMethod(intent, set_package, static_cast<jstring>(nullptr)) };
        if (jni_failed(env) || unpackaged == nullptr)
            return false;
        const jmethodID add_flags { env.GetMethodID(intent_type, "addFlags", "(I)Landroid/content/Intent;") };
        if (jni_failed(env) || add_flags == nullptr)
            return false;
        const jobject changed { env.CallObjectMethod(intent, add_flags, flag_activity_single_top) };
        return jni_failed(env) == false && changed != nullptr;
    }

    std::vector<notification_request> read_notification_requests(JNIEnv& env, const jobject manager)
    {
        std::vector<notification_request> requests {};
        if (manager == nullptr)
            return requests;
        const jni_local_frame frame { env };
        if (frame.pushed() == false)
            return requests;
        const jclass manager_type { env.GetObjectClass(manager) };
        const jmethodID get_active { env.GetMethodID(manager_type, "getActiveNotifications", "()[Landroid/service/notification/StatusBarNotification;") };
        if (jni_failed(env) || get_active == nullptr)
            return requests;
        const auto active { static_cast<jobjectArray>(env.CallObjectMethod(manager, get_active)) };
        if (jni_failed(env) || active == nullptr)
            return requests;
        const jstring name { env.NewStringUTF(notification_request_extra) };
        if (jni_failed(env) || name == nullptr)
            return requests;

        const jsize count { env.GetArrayLength(active) };
        for (jsize index = 0; index < count; ++index)
        {
            const jni_local_frame entry_frame { env };
            if (entry_frame.pushed() == false)
                return requests;
            const jobject posted { env.GetObjectArrayElement(active, index) };
            if (jni_failed(env) || posted == nullptr)
                continue;
            const jclass posted_type { env.GetObjectClass(posted) };
            std::optional<std::u8string> id { read_tag(env, posted, posted_type) };
            if (id.has_value() == false)
                continue;
            const jint code { read_request_code(env, posted, posted_type, name, notification_request_code(*id)) };
            requests.push_back({ std::move(*id), code });
        }
        return requests;
    }
}

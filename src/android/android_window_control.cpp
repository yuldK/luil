#include "android/android_window_control.h"

#include "android/android_text_input.h"
#include "android/device_request.h"
#include "android/java_vm.h"

#include <android/api-level.h>
#include <android/log.h>

namespace luil::android {
    namespace {
        // `Configuration.ORIENTATION_LANDSCAPE`다.
        constexpr jint configuration_landscape { 2 };
        // `WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE`(API 30)다.
        constexpr jint transient_bars_by_swipe { 2 };
        // `View.SYSTEM_UI_FLAG_HIDE_NAVIGATION`·`FULLSCREEN`·`IMMERSIVE_STICKY`다 (API 30 아래).
        constexpr jint immersive_flags { 0x2 | 0x4 | 0x1000 };
        // `Toast.LENGTH_LONG`이다.
        constexpr jint toast_length_long { 1 };

        // 객체의 인자 없는 메서드 하나를 불러 객체를 받는다. 실패하면 nullptr다.
        [[nodiscard]] jobject call_object(JNIEnv& env, const jobject target, const char* const name, const char* const signature)
        {
            if (target == nullptr)
                return nullptr;
            const jclass type { env.GetObjectClass(target) };
            const jmethodID method { env.GetMethodID(type, name, signature) };
            if (jni_failed(env) || method == nullptr)
                return nullptr;
            const jobject result { env.CallObjectMethod(target, method) };
            return jni_failed(env) ? nullptr : result;
        }

        // 객체의 인자 없는 int 메서드다. 실패하면 nullopt다.
        [[nodiscard]] std::optional<jint> call_int(JNIEnv& env, const jobject target, const char* const name)
        {
            if (target == nullptr)
                return std::nullopt;
            const jclass type { env.GetObjectClass(target) };
            const jmethodID method { env.GetMethodID(type, name, "()I") };
            if (jni_failed(env) || method == nullptr)
                return std::nullopt;
            const jint result { env.CallIntMethod(target, method) };
            if (jni_failed(env))
                return std::nullopt;
            return result;
        }

        // 지금 화면의 회전이다 (`Surface.ROTATION_*`). 읽지 못하면 -1이다.
        //  - Android 11부터는 Activity가 사는 디스플레이(`getDisplay`)를, 그 아래는 기본 디스플레이를 본다.
        [[nodiscard]] jint read_rotation(JNIEnv& env, const jobject activity)
        {
            jobject display { nullptr };
            if (android_get_device_api_level() >= 30)
                display = call_object(env, activity, "getDisplay", "()Landroid/view/Display;");
            else
                display = call_object(env, call_object(env, activity, "getWindowManager", "()Landroid/view/WindowManager;"), "getDefaultDisplay", "()Landroid/view/Display;");
            return call_int(env, display, "getRotation").value_or(-1);
        }

        // 지금 구성이 가로인가다. 회전과 함께 읽어야 자연 방향이 가로인 기기에서도 맞는 고정 값을 고른다.
        [[nodiscard]] bool read_landscape(JNIEnv& env, const jobject activity)
        {
            const jobject resources { call_object(env, activity, "getResources", "()Landroid/content/res/Resources;") };
            const jobject configuration { call_object(env, resources, "getConfiguration", "()Landroid/content/res/Configuration;") };
            if (configuration == nullptr)
                return false;
            const jclass type { env.GetObjectClass(configuration) };
            const jfieldID field { env.GetFieldID(type, "orientation", "I") };
            if (jni_failed(env) || field == nullptr)
                return false;
            const jint orientation { env.GetIntField(configuration, field) };
            if (jni_failed(env))
                return false;
            return orientation == configuration_landscape;
        }
    }

    void apply_screen_orientation(JNIEnv& env, const jobject activity, const screen_orientation request, std::optional<int>& original)
    {
        const jni_local_frame frame { env };
        if (frame.pushed() == false)
            return;
        if (original.has_value() == false)
        {
            const std::optional<jint> value { call_int(env, activity, "getRequestedOrientation") };
            if (value.has_value() == false)
                return;
            original = *value;
        }

        const jint rotation { request == screen_orientation::current ? read_rotation(env, activity) : -1 };
        const bool landscape { request == screen_orientation::current && read_landscape(env, activity) };
        const int value { activity_orientation(request, rotation, landscape).value_or(*original) };

        const jclass type { env.GetObjectClass(activity) };
        const jmethodID set_requested { env.GetMethodID(type, "setRequestedOrientation", "(I)V") };
        if (jni_failed(env) || set_requested == nullptr)
            return;
        env.CallVoidMethod(activity, set_requested, static_cast<jint>(value));
        if (jni_failed(env))
            return;
        // 기기마다 다른 회전과 고른 값을 logcat에서 바로 맞대 보는 자리다.
        __android_log_print(ANDROID_LOG_INFO, "luil", "requested orientation %d (rotation %d, landscape %d)", value, static_cast<int>(rotation), landscape ? 1 : 0);
    }

    void perform_haptic_feedback(JNIEnv& env, const jobject activity, const int constant)
    {
        const jni_local_frame frame { env };
        if (frame.pushed() == false)
            return;
        const jobject decor { call_object(env, call_object(env, activity, "getWindow", "()Landroid/view/Window;"), "getDecorView", "()Landroid/view/View;") };
        if (decor == nullptr)
            return;
        const jclass view_type { env.FindClass("android/view/View") };
        if (jni_failed(env) || view_type == nullptr)
            return;
        const jmethodID perform { env.GetMethodID(view_type, "performHapticFeedback", "(I)Z") };
        if (jni_failed(env) || perform == nullptr)
            return;
        const jboolean performed { env.CallBooleanMethod(decor, perform, static_cast<jint>(constant)) };
        if (jni_failed(env))
            return;
        // 사용자가 터치 피드백을 껐으면 시스템이 거절한다. 울리지 않은 까닭을 logcat에서 가른다.
        __android_log_print(ANDROID_LOG_DEBUG, "luil", "haptic feedback %d performed %d", constant, performed ? 1 : 0);
    }

    void show_long_toast(JNIEnv& env, const jobject activity, const std::u8string_view text)
    {
        const auto show = [&env, activity, text] {
            const jni_local_frame frame { env };
            if (frame.pushed() == false)
                return false;
            const jclass toast_type { env.FindClass("android/widget/Toast") };
            if (jni_failed(env) || toast_type == nullptr)
                return false;
            const jmethodID make_text { env.GetStaticMethodID(toast_type, "makeText", "(Landroid/content/Context;Ljava/lang/CharSequence;I)Landroid/widget/Toast;") };
            if (jni_failed(env) || make_text == nullptr)
                return false;
            const jmethodID show_toast { env.GetMethodID(toast_type, "show", "()V") };
            if (jni_failed(env) || show_toast == nullptr)
                return false;
            // JNI의 글은 modified UTF-8이다. BMP 밖 글자는 그대로 넘기면 깨진다.
            const jstring message { env.NewStringUTF(modified_utf8_from_utf8(text).c_str()) };
            if (jni_failed(env) || message == nullptr)
                return false;
            const jobject toast { env.CallStaticObjectMethod(toast_type, make_text, activity, message, toast_length_long) };
            if (jni_failed(env) || toast == nullptr)
                return false;
            env.CallVoidMethod(toast, show_toast);
            return jni_failed(env) == false;
        };
        if (show() == false)
            __android_log_print(ANDROID_LOG_WARN, "luil", "Failed to show the toast.");
    }

    void apply_system_bars(JNIEnv& env, const jobject activity, const system_bars_mode mode)
    {
        const jni_local_frame frame { env };
        if (frame.pushed() == false)
            return;
        const bool hide { mode == system_bars_mode::immersive };
        const jobject window { call_object(env, activity, "getWindow", "()Landroid/view/Window;") };
        if (window == nullptr)
            return;

        if (android_get_device_api_level() >= 30)
        {
            // call_object가 자기 안에서 예외를 거두고 nullptr을 돌려주므로 여기서는 nullptr만 본다.
            const jobject controller { call_object(env, window, "getInsetsController", "()Landroid/view/WindowInsetsController;") };
            if (controller == nullptr)
                return;
            const jclass types { env.FindClass("android/view/WindowInsets$Type") };
            if (jni_failed(env) || types == nullptr)
                return;
            const jclass controller_type { env.FindClass("android/view/WindowInsetsController") };
            if (jni_failed(env) || controller_type == nullptr)
                return;
            const jmethodID system_bars { env.GetStaticMethodID(types, "systemBars", "()I") };
            if (jni_failed(env) || system_bars == nullptr)
                return;
            const jmethodID set_behavior { env.GetMethodID(controller_type, "setSystemBarsBehavior", "(I)V") };
            if (jni_failed(env) || set_behavior == nullptr)
                return;
            const jmethodID change { env.GetMethodID(controller_type, hide ? "hide" : "show", "(I)V") };
            if (jni_failed(env) || change == nullptr)
                return;
            const jint bars { env.CallStaticIntMethod(types, system_bars) };
            if (jni_failed(env))
                return;
            // 쓸어 꺼낸 막대가 잠시 뒤 다시 숨는 몰입 모드다. 보일 때도 행동을 그대로 두어 다음 숨김이 같다.
            if (hide)
            {
                env.CallVoidMethod(controller, set_behavior, transient_bars_by_swipe);
                if (jni_failed(env))
                    return;
            }
            env.CallVoidMethod(controller, change, bars);
            static_cast<void>(jni_failed(env));
            return;
        }

        // API 30 아래는 decor view의 표시 플래그다. 막대 아이콘 색의 플래그(`apply_system_bar_icons`)와 같은
        // 칸을 나눠 쓰므로 읽어서 몰입 플래그만 바꾼다.
        const jobject decor { call_object(env, window, "getDecorView", "()Landroid/view/View;") };
        const std::optional<jint> flags { call_int(env, decor, "getSystemUiVisibility") };
        if (flags.has_value() == false)
            return;
        const jclass view_type { env.GetObjectClass(decor) };
        const jmethodID set_flags { env.GetMethodID(view_type, "setSystemUiVisibility", "(I)V") };
        if (jni_failed(env) || set_flags == nullptr)
            return;
        env.CallVoidMethod(decor, set_flags, hide ? (*flags | immersive_flags) : (*flags & ~immersive_flags));
        static_cast<void>(jni_failed(env));
    }
    int read_target_sdk(JNIEnv& env, const jobject activity)
    {
        jni_local_frame frame { env };
        if (frame.pushed() == false)
            return 0;
        const jobject info { call_object(env, activity, "getApplicationInfo", "()Landroid/content/pm/ApplicationInfo;") };
        if (info == nullptr)
            return 0;
        const jfieldID field { env.GetFieldID(env.GetObjectClass(info), "targetSdkVersion", "I") };
        if (jni_failed(env) || field == nullptr)
            return 0;
        const jint value { env.GetIntField(info, field) };
        return jni_failed(env) ? 0 : static_cast<int>(value);
    }

    bool has_permission(JNIEnv& env, const jobject activity, const char* const permission)
    {
        jni_local_frame frame { env };
        if (frame.pushed() == false || activity == nullptr || permission == nullptr)
            return false;
        const jclass type { env.GetObjectClass(activity) };
        const jmethodID check { env.GetMethodID(type, "checkSelfPermission", "(Ljava/lang/String;)I") };
        if (jni_failed(env) || check == nullptr)
            return false;
        const jstring name { env.NewStringUTF(permission) };
        if (jni_failed(env) || name == nullptr)
            return false;
        // `PackageManager.PERMISSION_GRANTED`는 0이다.
        const jint result { env.CallIntMethod(activity, check, name) };
        return jni_failed(env) == false && result == 0;
    }

    void request_permission(JNIEnv& env, const jobject activity, const char* const permission)
    {
        jni_local_frame frame { env };
        if (frame.pushed() == false || activity == nullptr || permission == nullptr)
            return;
        const jclass type { env.GetObjectClass(activity) };
        const jmethodID request { env.GetMethodID(type, "requestPermissions", "([Ljava/lang/String;I)V") };
        if (jni_failed(env) || request == nullptr)
            return;
        const jclass string_type { env.FindClass("java/lang/String") };
        if (jni_failed(env) || string_type == nullptr)
            return;
        const jstring name { env.NewStringUTF(permission) };
        if (jni_failed(env) || name == nullptr)
            return;
        const jobjectArray names { env.NewObjectArray(1, string_type, name) };
        if (jni_failed(env) || names == nullptr)
            return;
        // 요청 번호는 결과 콜백이 쓰는 것이라 우리에게는 뜻이 없다. 하위 16비트 안의 값이면 된다.
        constexpr jint request_code { 0x4c4e };
        env.CallVoidMethod(activity, request, names, request_code);
        if (jni_failed(env))
            __android_log_print(ANDROID_LOG_WARN, "luil", "requestPermissions failed for %s", permission);
    }
}

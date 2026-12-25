#include "android/android_clipboard.h"
#include "android/android_system_theme.h"
#include "android/android_window_control.h"
#include "android/java_vm.h"
#include "android/notification_intent.h"
#include "host/notification_queue.h"
#include "luil/app/platform_services.h"
#include "luil/app/secret_store.h"
#include "luil/net/http_client.h"
#include "net/websocket_transport.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <jni.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

// 가짜 JNIEnv로 시스템 색·대비·막대·햅틱·권한 읽기와 쓰기의 JNI 흐름을 잠근다 (android_settings_tests.cpp와 같은 틀).
//  - 실패 지점 번호의 호출 하나가 예외를 남기고 null이나 0을 돌려준다. 지점을 바꿔 가며 모두 친다.
//  - 틀을 여는 첫 호출(지점 1)도 친다. `frame.pushed() == false`만 보고 돌아가는 자리가 많아, 틀을 얻지 못했을 때 남은 예외는
//    `jni_local_frame`의 생성자가 거둔다. 호출부마다 거두지 않아도 예외가 남지 않는지를 모든 읽기와 쓰기에서 본다.
//  - 값을 읽는 `GetIntField`·`GetStaticIntField`도 실패 지점이다. 읽은 값을 쓰기 전에 예외를 거두는지, 모든 JNI 호출이
//    앞 호출의 예외를 거둔 뒤에 불리는지(예외가 남은 채 부른 호출 수 0)를 아홉 읽기와 쓰기 모두에서 본다.
//  - 읽기의 틀은 API 수준에 따라 갈린다. 기기에서 JNI 호출이 하나도 없으면 그 읽기는 SKIP한다.
//  - 주소 열기와 비밀 저장소처럼 thread를 JVM에 붙이는 길은 가짜 JavaVM으로 같은 가짜 JNIEnv를 내준다.
//  - 클립보드는 글·HTML·그림 URI를 다 든 클립과 글 없는 URI 항목으로 읽기의 모든 갈래를 지난다.
namespace {
    struct fake_state
    {
        int calls { 0 };
        int fail_at { 0 };
        // 둘째 실패 지점이다. 예외를 거둔 뒤의 호출도 실패하는 자리를 본다.
        int also_fail_at { 0 };
        // 이 지점의 호출은 예외 없이 null이나 0을 돌려준다.
        int null_at { 0 };
        bool pending { false };
        int pushed { 0 };
        int popped { 0 };
        int calls_while_pending { 0 };
        int null_method_calls { 0 };
        int void_calls { 0 };
        // `getColor`가 돌려주는 색과 `getContrast`가 돌려주는 값이다. 고대비는 1이 높음이다.
        jint color { static_cast<jint>(0xFF3A7BD5U) };
        jfloat contrast { 1.0f };
        // `targetSdkVersion`과 `Configuration.orientation`(가로는 2)이다.
        jint target_sdk { 34 };
        jint orientation { 2 };
        // `PackageManager.PERMISSION_GRANTED`는 0이다.
        jint permission { 0 };
        jboolean performed { JNI_TRUE };
        // `Toast.makeText`가 받은 시간이다. 부르지 않았으면 -1이다.
        jint toast_length { -1 };
        // 클립 항목의 `getText`가 null이다 (글 없는 URI 항목).
        bool clip_text_missing { false };
        // `CharSequence.length`의 답이다. 읽는 글 "hello"의 길이다.
        jint text_length { 5 };
        // 글을 네이티브로 옮긴 수다 (`GetStringUTFChars`).
        int texts_copied { 0 };
        // 클립의 글이다. 비지 않으면 글 길이와 구간 읽기, `substring`이 이 글로 답하고 구간 읽기도 실패 지점이 된다.
        std::u16string clip_text {};
        // `substring`이 떼어 낸 글이다.
        std::string line_text {};
        // `ContentResolver.getType`의 답이다.
        const char* mime { "image/png" };
        // `InputStream.read`를 부른 수다. 첫 번은 네 바이트, 그 뒤는 끝(-1)이다.
        int reads { 0 };
        // `KeyStore.getKey`가 null이다 (아직 키가 없다).
        bool key_missing { false };
        // `NewByteArray`가 예외 없이 null이다.
        bool byte_array_missing { false };
        bool bad_open_signature { false };
        bool fail_allocation { false };
        std::optional<std::vector<jbyte>> websocket_frame {};
        // 이 이름의 객체 호출은 예외 없이 null을 돌려준다. WebSocket 전송부가 시한을 넘겼다고 알리는 답이다.
        std::string_view null_call {};
        // 마지막 `NewByteArray`와 `KeyStore.getKey`의 지점 번호다. 그 자리만 골라 칠 때 쓴다.
        int byte_array_call { 0 };
        int get_key_call { 0 };
        // 알림 Intent를 바꾼 호출과 그 값이다. 비교에 드는 칸을 더 바꾸지 않는지 본다.
        std::vector<std::string> intent_changes {};
        // `getActiveNotifications`가 주는 알림이다. tag가 null일 수 있고 번호를 적지 않은 알림도 있다.
        std::vector<std::pair<const char*, std::optional<jint>>> posted {};
        std::size_t posted_index { 0 };
    };

    fake_state* current { nullptr };
    JNIEnv* current_env { nullptr };
    int marker { 0 };
    // `getType`의 답과 그 `toString`이다. 어느 글을 읽는지 가른다.
    int mime_marker { 0 };
    int mime_text_marker { 0 };
    // `substring`의 답이다.
    int line_marker { 0 };
    // `getActiveNotifications`의 답과 지금 보는 알림의 tag다.
    int posted_marker { 0 };
    int tag_marker { 0 };
    // `Cipher.getIV`의 답이다. 길이가 12바이트다.
    int iv_marker { 0 };

    [[nodiscard]] jobject object() noexcept
    {
        return reinterpret_cast<jobject>(&marker);
    }

    // 메서드와 필드 번호는 이름 글의 주소를 그대로 쓴다. 이름은 코드에 든 글자라 수명이 길다.
    [[nodiscard]] std::string_view method_name(const jmethodID method) noexcept
    {
        return reinterpret_cast<const char*>(method);
    }

    [[nodiscard]] std::string_view field_name(const jfieldID field) noexcept
    {
        return reinterpret_cast<const char*>(field);
    }

    // 예외가 남은 채 부른 JNI 호출을 센다.
    void note() noexcept
    {
        if (current->pending)
            ++current->calls_while_pending;
    }

    // 실패 지점을 세는 호출 하나다. 실패를 주입하지 않는 호출은 `note`만 부른다.
    [[nodiscard]] bool step() noexcept
    {
        note();
        ++current->calls;
        if (current->calls == current->null_at)
            return true;
        if (current->calls != current->fail_at
            && current->calls != current->also_fail_at)
            return false;
        current->pending = true;
        return true;
    }

    jint JNICALL push_local_frame(JNIEnv*, const jint)
    {
        if (step())
            return JNI_ERR;
        ++current->pushed;
        return JNI_OK;
    }

    jobject JNICALL pop_local_frame(JNIEnv*, jobject)
    {
        note();
        ++current->popped;
        return nullptr;
    }

    jboolean JNICALL exception_check(JNIEnv*)
    {
        return current->pending ? JNI_TRUE : JNI_FALSE;
    }

    void JNICALL exception_clear(JNIEnv*)
    {
        current->pending = false;
    }

    // 예외 꺼내기는 예외가 남아도 불러도 되는 JNI다. 세지 않는다.
    jthrowable JNICALL exception_occurred(JNIEnv*)
    {
        return reinterpret_cast<jthrowable>(&marker);
    }

    jboolean JNICALL is_instance_of(JNIEnv*, jobject, jclass)
    {
        note();
        return JNI_TRUE;
    }

    jobject JNICALL new_global_ref(JNIEnv*, const jobject reference)
    {
        note();
        return reference;
    }

    // 지역 참조 지우기는 예외가 남아도 불러도 되는 JNI다. 세지 않는다.
    void JNICALL delete_local_ref(JNIEnv*, jobject)
    {
    }

    jclass JNICALL find_class(JNIEnv*, const char*)
    {
        if (step())
            return nullptr;
        return reinterpret_cast<jclass>(&marker);
    }

    jclass JNICALL get_object_class(JNIEnv*, jobject)
    {
        note();
        return reinterpret_cast<jclass>(&marker);
    }

    jmethodID JNICALL get_method_id(JNIEnv*, jclass, const char* name, const char*)
    {
        if (step())
            return nullptr;
        if (current->bad_open_signature && std::string_view { name } == "open")
        {
            current->pending = true;
            return nullptr;
        }
        return reinterpret_cast<jmethodID>(const_cast<char*>(name));
    }

    jmethodID JNICALL get_static_method_id(JNIEnv*, jclass, const char* name, const char*)
    {
        if (step())
            return nullptr;
        return reinterpret_cast<jmethodID>(const_cast<char*>(name));
    }

    jfieldID JNICALL get_field_id(JNIEnv*, jclass, const char* name, const char*)
    {
        if (step())
            return nullptr;
        return reinterpret_cast<jfieldID>(const_cast<char*>(name));
    }

    jfieldID JNICALL get_static_field_id(JNIEnv*, jclass, const char* name, const char*)
    {
        if (step())
            return nullptr;
        return reinterpret_cast<jfieldID>(const_cast<char*>(name));
    }

    jint JNICALL get_int_field(JNIEnv*, jobject, const jfieldID field)
    {
        if (step())
            return 0;
        if (field_name(field) == "targetSdkVersion")
            return current->target_sdk;
        return current->orientation;
    }

    jint JNICALL get_static_int_field(JNIEnv*, jclass, const jfieldID)
    {
        if (step())
            return 0;
        return 0x0106001d;
    }

    jobject JNICALL new_object_v(JNIEnv*, jclass, jmethodID, va_list)
    {
        if (step())
            return nullptr;
        return object();
    }

    jstring JNICALL new_string_utf(JNIEnv*, const char*)
    {
        if (step())
            return nullptr;
        return reinterpret_cast<jstring>(&marker);
    }

    const char* JNICALL get_string_utf_chars(JNIEnv*, const jstring text, jboolean*)
    {
        if (step())
            return nullptr;
        ++current->texts_copied;
        if (reinterpret_cast<const int*>(text) == &tag_marker)
            return current->posted[current->posted_index].first;
        if (reinterpret_cast<const int*>(text) == &line_marker)
            return current->line_text.c_str();
        return reinterpret_cast<const int*>(text) == &mime_text_marker ? current->mime : "hello";
    }

    // 글 놓기는 예외가 남아도 불러도 되는 JNI다. 세지 않는다.
    void JNICALL release_string_utf_chars(JNIEnv*, jstring, const char*)
    {
    }

    jbyteArray JNICALL new_byte_array(JNIEnv*, const jsize)
    {
        const bool failed { step() };
        current->byte_array_call = current->calls;
        if (current->fail_allocation)
        {
            current->pending = true;
            return nullptr;
        }
        if (failed || current->byte_array_missing)
            return nullptr;
        return reinterpret_cast<jbyteArray>(&marker);
    }

    jstring JNICALL new_string(JNIEnv*, const jchar*, const jsize)
    {
        if (step())
            return nullptr;
        return reinterpret_cast<jstring>(&marker);
    }

    // 글 길이와 구간 읽기는 받은 글에 맞춰 부르면 예외를 내지 않는다. 클립의 글을 정하지 않았으면 빈 글이다.
    jsize JNICALL get_string_length(JNIEnv*, jstring)
    {
        note();
        return static_cast<jsize>(current->clip_text.size());
    }

    void JNICALL get_string_region(JNIEnv*, jstring, const jsize start, const jsize count, jchar* output)
    {
        if (current->clip_text.empty())
        {
            note();
            return;
        }
        if (step())
            return;
        if (start < 0 || count < 0 || static_cast<std::size_t>(start) + static_cast<std::size_t>(count) > current->clip_text.size())
        {
            current->pending = true;
            return;
        }
        std::copy_n(current->clip_text.data() + start, count, output);
    }

    jobject JNICALL get_static_object_field(JNIEnv*, jclass, jfieldID)
    {
        note();
        return object();
    }

    // 전역 참조 지우기는 예외가 남아도 불러도 되는 JNI다. 세지 않는다.
    void JNICALL delete_global_ref(JNIEnv*, jobject)
    {
    }

    void JNICALL get_byte_array_region(JNIEnv*, jbyteArray, const jsize start, const jsize count, jbyte* output)
    {
        if (step() || current->websocket_frame.has_value() == false)
            return;
        const auto& frame { *current->websocket_frame };
        if (start < 0 || count < 0 || static_cast<std::size_t>(start) + static_cast<std::size_t>(count) > frame.size())
        {
            current->pending = true;
            return;
        }
        std::copy_n(frame.data() + start, count, output);
    }

    void JNICALL set_byte_array_region(JNIEnv*, jbyteArray, const jsize, const jsize, const jbyte*)
    {
        static_cast<void>(step());
    }

    // 배열 길이는 예외를 내지 않는다. 암호문은 태그만큼인 16바이트로 둔다.
    jsize JNICALL get_array_length(JNIEnv*, const jarray array)
    {
        note();
        if (reinterpret_cast<const int*>(array) == &posted_marker)
            return static_cast<jsize>(current->posted.size());
        if (current->websocket_frame.has_value())
            return static_cast<jsize>(current->websocket_frame->size());
        return reinterpret_cast<const int*>(array) == &iv_marker ? 12 : 16;
    }

    jobjectArray JNICALL new_object_array(JNIEnv*, const jsize, jclass, jobject)
    {
        if (step())
            return nullptr;
        return reinterpret_cast<jobjectArray>(&marker);
    }

    jobject JNICALL get_object_array_element(JNIEnv*, jobjectArray, const jsize index)
    {
        if (step())
            return nullptr;
        current->posted_index = static_cast<std::size_t>(index);
        return object();
    }

    // 필드 읽기는 예외를 내지 않는다.
    jobject JNICALL get_object_field(JNIEnv*, jobject, jfieldID)
    {
        note();
        return object();
    }

    jobject JNICALL call_object_v(JNIEnv*, const jobject receiver, const jmethodID method, va_list arguments)
    {
        if (step())
            return nullptr;
        // 조회 실패 뒤 잘못 넘긴 null을 글 주소로 읽지 않고 호출 위반으로 남긴다.
        if (method == nullptr)
        {
            ++current->null_method_calls;
            current->pending = true;
            return nullptr;
        }
        const std::string_view name { method_name(method) };
        if (name == current->null_call)
            return nullptr;
        if (name == "setPackage")
            current->intent_changes.push_back(va_arg(arguments, jobject) == nullptr ? "setPackage null" : "setPackage value");
        else if (name == "addFlags")
            current->intent_changes.push_back("addFlags " + std::to_string(va_arg(arguments, jint)));
        else if (name.starts_with("set") || name.starts_with("add"))
            current->intent_changes.emplace_back(name);
        if (name == "getActiveNotifications")
            return reinterpret_cast<jobject>(&posted_marker);
        if (name == "getTag")
            return current->posted[current->posted_index].first == nullptr ? nullptr : reinterpret_cast<jobject>(&tag_marker);
        if (name == "getText" && current->clip_text_missing)
            return nullptr;
        if (name == "getType")
            return reinterpret_cast<jobject>(&mime_marker);
        if (name == "toString" && reinterpret_cast<const int*>(receiver) == &mime_marker)
            return reinterpret_cast<jobject>(&mime_text_marker);
        if (name == "substring")
        {
            const jint begin { va_arg(arguments, jint) };
            const jint end { va_arg(arguments, jint) };
            if (begin < 0 || end < begin || static_cast<std::size_t>(end) > current->clip_text.size())
            {
                current->pending = true;
                return nullptr;
            }
            const std::u16string_view line { std::u16string_view { current->clip_text }.substr(static_cast<std::size_t>(begin), static_cast<std::size_t>(end - begin)) };
            current->line_text.clear();
            // 시험의 글은 ASCII다.
            for (const char16_t unit : line)
                current->line_text.push_back(static_cast<char>(unit));
            return reinterpret_cast<jobject>(&line_marker);
        }
        if (name == "getKey")
            current->get_key_call = current->calls;
        if (name == "getKey" && current->key_missing)
            return nullptr;
        if (name == "getIV")
            return reinterpret_cast<jobject>(&iv_marker);
        // HTTP 답의 헤더 줄이 없다. 헤더를 읽는 차례가 첫 줄에서 끝난다.
        if (name == "getHeaderField")
            return nullptr;
        return object();
    }

    jobject JNICALL call_static_object_v(JNIEnv*, jclass, const jmethodID method, va_list arguments)
    {
        if (step())
            return nullptr;
        if (method != nullptr && method_name(method) == "makeText")
        {
            static_cast<void>(va_arg(arguments, jobject));
            static_cast<void>(va_arg(arguments, jobject));
            current->toast_length = va_arg(arguments, jint);
        }
        return object();
    }

    jint JNICALL call_int_v(JNIEnv*, jobject, const jmethodID method, va_list arguments)
    {
        if (step())
            return 0;
        const std::string_view name { method_name(method) };
        if (name == "getColor")
            return current->color;
        if (name == "checkSelfPermission")
            return current->permission;
        if (name == "getInt")
        {
            static_cast<void>(va_arg(arguments, jobject));
            return current->posted[current->posted_index].second.value_or(va_arg(arguments, jint));
        }
        if (name == "getItemCount")
            return 1;
        if (name == "length")
            return current->text_length;
        if (name == "read")
            return ++current->reads == 1 ? 4 : -1;
        if (name == "getResponseCode")
            return 200;
        // `getRotation`과 `getSystemUiVisibility`는 0이다.
        return 0;
    }

    jint JNICALL call_static_int_v(JNIEnv*, jclass, jmethodID, va_list)
    {
        if (step())
            return 0;
        // `WindowInsets.Type.systemBars()`의 값은 어느 것이든 된다. 읽은 값이 쓰기로 넘어가는지만 본다.
        return 1;
    }

    jfloat JNICALL call_float_v(JNIEnv*, jobject, jmethodID, va_list)
    {
        if (step())
            return 0.0f;
        return current->contrast;
    }

    jboolean JNICALL call_boolean_v(JNIEnv*, jobject, jmethodID, va_list)
    {
        if (step())
            return JNI_FALSE;
        return current->performed;
    }

    void JNICALL call_void_v(JNIEnv*, jobject, jmethodID, va_list)
    {
        if (step())
            return;
        ++current->void_calls;
    }

    [[nodiscard]] JNINativeInterface make_table()
    {
        JNINativeInterface table {};
        table.PushLocalFrame = push_local_frame;
        table.PopLocalFrame = pop_local_frame;
        table.ExceptionCheck = exception_check;
        table.ExceptionClear = exception_clear;
        table.ExceptionOccurred = exception_occurred;
        table.IsInstanceOf = is_instance_of;
        table.NewObjectV = new_object_v;
        table.NewGlobalRef = new_global_ref;
        table.DeleteLocalRef = delete_local_ref;
        table.FindClass = find_class;
        table.GetObjectClass = get_object_class;
        table.GetMethodID = get_method_id;
        table.GetStaticMethodID = get_static_method_id;
        table.GetFieldID = get_field_id;
        table.GetStaticFieldID = get_static_field_id;
        table.GetIntField = get_int_field;
        table.GetStaticIntField = get_static_int_field;
        table.NewStringUTF = new_string_utf;
        table.GetStringUTFChars = get_string_utf_chars;
        table.ReleaseStringUTFChars = release_string_utf_chars;
        table.NewByteArray = new_byte_array;
        table.NewString = new_string;
        table.GetStringLength = get_string_length;
        table.GetStringRegion = get_string_region;
        table.GetStaticObjectField = get_static_object_field;
        table.DeleteGlobalRef = delete_global_ref;
        table.GetByteArrayRegion = get_byte_array_region;
        table.SetByteArrayRegion = set_byte_array_region;
        table.GetArrayLength = get_array_length;
        table.NewObjectArray = new_object_array;
        table.GetObjectArrayElement = get_object_array_element;
        table.GetObjectField = get_object_field;
        table.CallObjectMethodV = call_object_v;
        table.CallStaticObjectMethodV = call_static_object_v;
        table.CallIntMethodV = call_int_v;
        table.CallStaticIntMethodV = call_static_int_v;
        table.CallFloatMethodV = call_float_v;
        table.CallBooleanMethodV = call_boolean_v;
        table.CallVoidMethodV = call_void_v;
        return table;
    }

    // 호출 하나를 치를 가짜 환경이다. 살아 있는 동안만 `current`가 이 상태를 가리킨다.
    class fake_env
    {
    public:
        explicit fake_env(const int fail_at = 0)
            : table_ { make_table() }
            , env_ { &table_ }
        {
            state_.fail_at = fail_at;
            current = &state_;
            current_env = &env_;
        }
        fake_env(const fake_env&) = delete;
        fake_env(fake_env&&) = delete;
        fake_env& operator=(const fake_env&) = delete;
        fake_env& operator=(fake_env&&) = delete;
        ~fake_env()
        {
            current = nullptr;
            current_env = nullptr;
        }

        [[nodiscard]] JNIEnv& env() noexcept
        {
            return env_;
        }

        [[nodiscard]] const fake_state& state() const noexcept
        {
            return state_;
        }

    private:
        JNINativeInterface table_;
        JNIEnv env_;
        fake_state state_ {};
    };

    // 한 번의 호출이 남긴 상태와 답이다.
    struct outcome
    {
        fake_state state;
        int answer;
    };

    template <typename Run>
    [[nodiscard]] outcome run_once(Run&& run, const int fail_at = 0, const int also_fail_at = 0)
    {
        fake_env scope { fail_at };
        current->also_fail_at = also_fail_at;
        const int answer { run(scope.env()) };
        return outcome { scope.state(), answer };
    }

    // 지점 하나의 호출이 예외 없이 null을 주는 한 번이다. ART의 찾기 호출은 이렇게 답하지 않지만 틀린 답이 파일을 지우는 자리를 막는다.
    template <typename Run>
    [[nodiscard]] outcome run_once_null(Run&& run, const int null_at)
    {
        fake_env scope {};
        current->null_at = null_at;
        const int answer { run(scope.env()) };
        return outcome { scope.state(), answer };
    }

    // `detached_threads`가 살아 있는 동안은 붙이지 않은 thread를 JVM에 붙지 않은 thread로 답하고 붙이고 뗀 수를 센다.
    std::atomic<bool> threads_start_detached { false };
    std::atomic<int> attach_count { 0 };
    std::atomic<int> detach_count { 0 };
    thread_local bool thread_attached { false };

    // 지금 살아 있는 가짜 환경의 JNIEnv를 내주는 JavaVM이다. 따로 켜지 않으면 thread를 붙이지 않고 그 env를 쓰게 한다.
    jint JNICALL vm_get_env(JavaVM*, void** const env, jint)
    {
        if (threads_start_detached && thread_attached == false)
            return JNI_EDETACHED;
        *env = current_env;
        return JNI_OK;
    }

    jint JNICALL vm_attach_current_thread(JavaVM*, JNIEnv** const env, void*)
    {
        ++attach_count;
        thread_attached = true;
        *env = current_env;
        return JNI_OK;
    }

    jint JNICALL vm_detach_current_thread(JavaVM*)
    {
        ++detach_count;
        thread_attached = false;
        return JNI_OK;
    }

    [[nodiscard]] JNIInvokeInterface make_vm_table()
    {
        JNIInvokeInterface table {};
        table.GetEnv = vm_get_env;
        table.AttachCurrentThread = vm_attach_current_thread;
        table.DetachCurrentThread = vm_detach_current_thread;
        return table;
    }

    class detached_threads
    {
    public:
        detached_threads()
        {
            attach_count = 0;
            detach_count = 0;
            threads_start_detached = true;
        }
        detached_threads(const detached_threads&) = delete;
        detached_threads(detached_threads&&) = delete;
        detached_threads& operator=(const detached_threads&) = delete;
        detached_threads& operator=(detached_threads&&) = delete;
        ~detached_threads()
        {
            threads_start_detached = false;
        }
    };

    // 살아 있는 동안만 프로세스의 JavaVM이 가짜다. `open_url`과 비밀 저장소는 JNIEnv를 인자로 받지 않고 여기서 얻는다.
    class fake_vm_scope
    {
    public:
        fake_vm_scope()
            : table_ { make_vm_table() }
            , vm_ { &table_ }
        {
            luil::android::set_java_vm(&vm_);
        }
        fake_vm_scope(const fake_vm_scope&) = delete;
        fake_vm_scope(fake_vm_scope&&) = delete;
        fake_vm_scope& operator=(const fake_vm_scope&) = delete;
        fake_vm_scope& operator=(fake_vm_scope&&) = delete;
        ~fake_vm_scope()
        {
            luil::android::set_java_vm(nullptr);
        }

    private:
        JNIInvokeInterface table_;
        JavaVM vm_;
    };

    // 주소 열기가 쓸 앱 context를 적어 둔다. 이미 있으면 먼저 적힌 것을 쓴다.
    void capture_app_context()
    {
        fake_env scope {};
        luil::android::set_application_context(scope.env(), object());
    }

    // 실패 지점 하나를 친 결과다. 예외는 남지 않고, 틀은 닫혀야 한다.
    //  - 지점 1은 틀을 여는 호출이다. 틀을 얻지 못한 호출은 다른 JNI 호출을 하지 않고 돌아가야 한다.
    //  - 어느 지점에서도 예외가 남은 채 다음 JNI 호출을 부르면 안 된다.
    void check_clean(const outcome& failing, const int point)
    {
        CHECK_FALSE(failing.state.pending);
        if (point == 1)
            CHECK(failing.state.calls == 1);
        CHECK(failing.state.calls_while_pending == 0);
        CHECK(failing.state.null_method_calls == 0);
        CHECK(failing.state.popped == failing.state.pushed);
    }

    // 성공한 한 번을 기준으로 실패 지점을 모두 친다. 항목마다 따로 읽는 읽기처럼 지점마다 답이 다른 자리에 쓴다.
    template <typename Run>
    void check_clean_failure_points(Run&& run, const outcome& success)
    {
        for (int point { 1 }; point <= success.state.calls; ++point)
        {
            INFO("failure point " << point);
            check_clean(run_once(run, point), point);
        }
    }

    // 성공한 한 번을 기준으로 실패 지점을 모두 친다. 답은 `failure_answer`다.
    template <typename Run>
    void check_failure_points(Run&& run, const outcome& success, const int failure_answer)
    {
        for (int point { 1 }; point <= success.state.calls; ++point)
        {
            INFO("failure point " << point);
            const outcome failing { run_once(run, point) };
            CHECK(failing.answer == failure_answer);
            check_clean(failing, point);
        }
    }
}

// 프로세스에 하나인 context는 한 번 적으면 지울 수 없다. CTest는 test마다 프로세스를 따로 띄워 여기서 늘 비어 있고,
// 한 프로세스에 몰아 돌릴 때 먼저 적혔으면 건너뛴다.
namespace {
    // 비밀 저장소가 쓸 앱 폴더다. 기기 셸에는 정해진 임시 폴더가 없어 실행 파일이 도는 자리 아래에 둔다.
    class secret_folder
    {
    public:
        secret_folder()
            : path_ { std::filesystem::current_path() / ("luil_jni_secret_store-" + std::to_string(getpid())) }
        {
            std::filesystem::remove_all(path_);
            std::filesystem::create_directories(path_);
            luil::android::set_files_directory(path_.string().c_str());
        }
        secret_folder(const secret_folder&) = delete;
        secret_folder(secret_folder&&) = delete;
        secret_folder& operator=(const secret_folder&) = delete;
        secret_folder& operator=(secret_folder&&) = delete;
        ~secret_folder()
        {
            luil::android::set_files_directory(nullptr);
            std::error_code ignored {};
            std::filesystem::remove_all(path_, ignored);
        }

        [[nodiscard]] std::ptrdiff_t stored_files() const
        {
            return std::distance(std::filesystem::directory_iterator { directory() }, std::filesystem::directory_iterator {});
        }

        [[nodiscard]] std::filesystem::path directory() const
        {
            return path_ / "luil-secrets";
        }

    private:
        std::filesystem::path path_;
    };

    constexpr std::uint8_t sample_secret[] { 1, 2, 3, 4 };

    [[nodiscard]] int store_sample()
    {
        return luil::store_secret(u8"service", u8"name", sample_secret).status == luil::secret_store_status::ok ? 1 : 0;
    }

    // 예외를 글로 옮기는 동안 부르는 JNI 수다 (클래스, 메서드, `toString`, 글 읽기).
    constexpr int exception_text_calls { 4 };

    // 비밀 저장소의 실패 지점을 모두 친다.
    //  - 지점 1은 틀을 여는 호출이다. 저장소는 틀 없이도 일을 이어 성공한다.
    //  - 예외를 글로 옮기는 호출이 또 실패하는 자리까지 둘째 지점으로 친다.
    template <typename Run>
    void check_secret_failure_points(Run&& run, const outcome& success)
    {
        for (int point { 1 }; point <= success.state.calls; ++point)
        {
            INFO("failure point " << point);
            const outcome failing { run_once(run, point) };
            CHECK(failing.answer == (point == 1 ? success.answer : 0));
            CHECK_FALSE(failing.state.pending);
            CHECK(failing.state.calls_while_pending == 0);
            CHECK(failing.state.popped == failing.state.pushed);
            for (int second { point + 1 }; second <= point + exception_text_calls; ++second)
            {
                INFO("second failure point " << second);
                const outcome twice { run_once(run, point, second) };
                CHECK_FALSE(twice.state.pending);
                CHECK(twice.state.calls_while_pending == 0);
                CHECK(twice.state.popped == twice.state.pushed);
            }
        }
    }
}

TEST_CASE("Notification launch intent matches the home icon intent and reuses the running activity", "[android][jni_order][notification]")
{
    fake_env scope {};
    REQUIRE(luil::android::reuse_running_activity(scope.env(), object()));
    // data·identifier·category를 넣으면 시스템이 다른 intent로 보고 Activity를 하나 더 세운다. 부르는 것은 이 둘뿐이어야 한다.
    const std::vector<std::string> expected { "setPackage null", "addFlags 536870912" };
    CHECK(scope.state().intent_changes == expected);
    check_clean(outcome { scope.state(), 1 }, 0);
}

TEST_CASE("Notification launch intent stops cleanly at every failed JNI call", "[android][jni_order][notification]")
{
    const auto run = [](JNIEnv& env)
    {
        return luil::android::reuse_running_activity(env, object()) ? 1 : 0;
    };
    const outcome success { run_once(run) };
    REQUIRE(success.answer == 1);
    check_failure_points(run, success, 0);
    for (int point { 1 }; point <= success.state.calls; ++point)
    {
        INFO("null point " << point);
        const outcome missing { run_once_null(run, point) };
        CHECK(missing.answer == 0);
        check_clean(missing, point);
    }
}

TEST_CASE("Posted notifications give their ids and request codes", "[android][jni_order][notification]")
{
    constexpr std::u8string_view first { u8"job-2654638162" };
    constexpr std::u8string_view second { u8"job-2883736789" };
    REQUIRE(luil::notification_request_code(first) == luil::notification_request_code(second));
    fake_env scope {};
    // tag가 없는 알림은 라이브러리가 올린 것이 아니다. 번호가 없는 알림은 id의 해시로 본다.
    current->posted = { { "job-2654638162", 7 }, { nullptr, 8 }, { "plain", std::nullopt } };
    const std::vector<luil::notification_request> requests { luil::android::read_notification_requests(scope.env(), object()) };
    REQUIRE(requests.size() == 2u);
    CHECK(requests[0].id == first);
    CHECK(requests[0].code == 7);
    CHECK(requests[1].id == u8"plain");
    CHECK(requests[1].code == luil::notification_request_code(u8"plain"));
    check_clean(outcome { scope.state(), 1 }, 0);
}

TEST_CASE("Reading posted notifications leaves no pending exception when any JNI call fails", "[android][jni_order][notification]")
{
    const auto run = [](JNIEnv& env)
    {
        current->posted = { { "one", 1 }, { "two", 2 } };
        return static_cast<int>(luil::android::read_notification_requests(env, object()).size());
    };
    const outcome success { run_once(run) };
    REQUIRE(success.answer == 2);
    check_clean_failure_points(run, success);
    for (int point { 1 }; point <= success.state.calls; ++point)
    {
        INFO("null point " << point);
        check_clean(run_once_null(run, point), point);
    }
}

TEST_CASE("App context capture leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    if (luil::android::application_context() != nullptr)
    {
        SKIP("The app context was captured earlier in this process.");
    }
    const auto run = [](JNIEnv& env)
    {
        luil::android::set_application_context(env, object());
        return luil::android::application_context() != nullptr ? 1 : 0;
    };
    // `FindClass`, `GetMethodID`, `getApplicationContext` 셋이 예외를 낼 수 있다. 성공 뒤에는 다시 불러도 호출이 없어, 지점을 먼저 친다.
    constexpr int failure_points { 3 };
    for (int point { 1 }; point <= failure_points; ++point)
    {
        INFO("failure point " << point);
        const outcome failing { run_once(run, point) };
        CHECK(failing.answer == 0);
        CHECK_FALSE(failing.state.pending);
        CHECK(failing.state.calls == point);
        CHECK(failing.state.calls_while_pending == 0);
    }
    const outcome success { run_once(run) };
    CHECK(success.answer == 1);
    CHECK(success.state.calls == failure_points);
    CHECK(success.state.calls_while_pending == 0);
}

TEST_CASE("System bar icons leave no pending exception when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        luil::android::apply_system_bar_icons(env, object(), true);
        return 0;
    };
    const outcome success { run_once(run) };
    REQUIRE(success.state.calls > 1);
    CHECK(success.state.void_calls == 1);
    CHECK(success.state.popped == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("Dynamic accent keeps its answer when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        return luil::android::read_dynamic_accent(env, object()).has_value() ? 1 : 0;
    };
    const outcome success { run_once(run) };
    if (success.state.calls == 0)
    {
        SKIP("Dynamic accent needs API 31 or later.");
    }
    REQUIRE(success.state.calls > 1);
    CHECK(success.answer == 1);
    CHECK(success.state.popped == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("High contrast keeps its answer when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        return luil::android::read_high_contrast(env, object()) ? 1 : 0;
    };
    const outcome success { run_once(run) };
    if (success.state.calls == 0)
    {
        SKIP("High contrast needs API 34 or later.");
    }
    REQUIRE(success.state.calls > 1);
    CHECK(success.answer == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("Target SDK keeps its answer when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        return luil::android::read_target_sdk(env, object());
    };
    const outcome success { run_once(run) };
    REQUIRE(success.state.calls > 1);
    CHECK(success.answer == 34);
    check_failure_points(run, success, 0);
}

TEST_CASE("Permission check keeps its answer when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        return luil::android::has_permission(env, object(), "android.permission.POST_NOTIFICATIONS") ? 1 : 0;
    };
    const outcome success { run_once(run) };
    REQUIRE(success.state.calls > 1);
    CHECK(success.answer == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("Haptic feedback leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        luil::android::perform_haptic_feedback(env, object(), 0);
        return 0;
    };
    const outcome success { run_once(run) };
    REQUIRE(success.state.calls > 1);
    CHECK(success.state.popped == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("A long toast is shown once and leaves no pending exception when any JNI call fails", "[android][jni_order][runtime_failure]")
{
    const auto run = [](JNIEnv& env)
    {
        luil::android::show_long_toast(env, object(), u8"The logic thread stopped.");
        return 0;
    };
    const outcome success { run_once(run) };
    REQUIRE(success.state.calls > 1);
    // `Toast.LENGTH_LONG`은 1이다. void 호출은 `show` 하나다.
    CHECK(success.state.toast_length == 1);
    CHECK(success.state.void_calls == 1);
    CHECK(success.state.popped == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("System bars leave no pending exception when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        luil::android::apply_system_bars(env, object(), luil::system_bars_mode::immersive);
        return 0;
    };
    const outcome success { run_once(run) };
    REQUIRE(success.state.calls > 1);
    CHECK(success.state.void_calls >= 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("Permission request leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        luil::android::request_permission(env, object(), "android.permission.POST_NOTIFICATIONS");
        return 0;
    };
    const outcome success { run_once(run) };
    REQUIRE(success.state.calls > 1);
    CHECK(success.state.void_calls == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("Screen orientation leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        std::optional<int> original {};
        luil::android::apply_screen_orientation(env, object(), luil::screen_orientation::current, original);
        return 0;
    };
    const outcome success { run_once(run) };
    REQUIRE(success.state.calls > 1);
    CHECK(success.state.void_calls == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("Copying text leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        return luil::android::copy_text_to_clipboard(env, object(), u8"hello") ? 1 : 0;
    };
    const outcome success { run_once(run) };
    CHECK(success.answer == 1);
    CHECK(success.state.void_calls == 1);
    CHECK(success.state.popped == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("Copying rich text leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        return luil::android::copy_rich_text_to_clipboard(env, object(), u8"hello", u8"<b>hello</b>") ? 1 : 0;
    };
    const outcome success { run_once(run) };
    CHECK(success.answer == 1);
    CHECK(success.state.void_calls == 1);
    CHECK(success.state.popped == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("Reading clipboard text leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        return luil::android::read_text_from_clipboard(env, object(), true, luil::default_max_paste_units).has_value() ? 1 : 0;
    };
    const outcome success { run_once(run) };
    CHECK(success.answer == 1);
    CHECK(success.state.popped == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("Clipboard text over the limit is refused with its length before it is copied", "[android][clipboard_limit][jni_order]")
{
    const auto read = [](JNIEnv& env, const std::size_t max_units)
    {
        std::size_t rejected { 99 };
        const bool has_text { luil::android::read_text_from_clipboard(env, object(), true, max_units, &rejected).has_value() };
        return static_cast<int>(rejected) * 2 + (has_text ? 1 : 0);
    };
    // 상한과 같은 길이는 받는다.
    const outcome exact { run_once([&read](JNIEnv& env) { return read(env, 5); }) };
    CHECK(exact.answer == 1);
    CHECK(exact.state.texts_copied == 1);

    const auto refuse = [&read](JNIEnv& env) { return read(env, 4); };
    const outcome over { run_once(refuse) };
    CHECK(over.answer == 10);
    CHECK(over.state.texts_copied == 0);
    CHECK(over.state.popped == 1);
    // 길이를 읽지 못하면 넘었다고도, 읽었다고도 하지 않는다.
    check_failure_points(refuse, over, 0);
}

TEST_CASE("A single-line field reads the first clipboard line and measures the limit by it", "[android][clipboard_limit][jni_order]")
{
    std::u16string clip {};
    std::size_t max_units { 0 };
    std::optional<std::u8string> text {};
    // 답은 거절한 길이의 두 배에 글을 받았는지를 더한 값이다. 실패 지점마다 0이어야 한다.
    const auto run = [&](JNIEnv& env)
    {
        current->clip_text = clip;
        current->text_length = static_cast<jint>(clip.size());
        std::size_t rejected { 99 };
        text = luil::android::read_text_from_clipboard(env, object(), false, max_units, &rejected);
        return static_cast<int>(rejected) * 2 + (text.has_value() ? 1 : 0);
    };

    SECTION("a short first line passes however long the rest is")
    {
        clip = u"first" + std::u16string { GENERATE(u'\r', u'\n', u'\t') } + std::u16string(10000, u'x');
        max_units = 5;
        const outcome accepted { run_once(run) };
        CHECK(accepted.answer == 1);
        CHECK(text == u8"first");
        CHECK(accepted.state.texts_copied == 1);
        CHECK(accepted.state.popped == 1);
        check_failure_points(run, accepted, 0);
    }
    SECTION("a long first line is refused with its own length before it is copied")
    {
        // 한 번에 읽는 구간보다 길다.
        clip = std::u16string(5000, u'a') + u"\n" + std::u16string(5000, u'x');
        max_units = 4999;
        const outcome refused { run_once(run) };
        CHECK(refused.answer == 10000);
        CHECK(refused.state.texts_copied == 0);
        CHECK(refused.state.popped == 1);
        check_failure_points(run, refused, 0);

        max_units = 5000;
        CHECK(run_once(run).answer == 1);
        // 실패할 때 긴 글을 다 찍지 않게 묶는다.
        CHECK((text == std::u8string(5000, u8'a')));
    }
    SECTION("text that starts with a line break is empty")
    {
        clip = u"\nsecond";
        const outcome empty { run_once(run) };
        CHECK(empty.answer == 1);
        CHECK(text == u8"");
        CHECK(empty.state.texts_copied == 0);
        check_failure_points(run, empty, 0);
    }
    SECTION("text without a line break is one line")
    {
        clip = u"only";
        max_units = 3;
        CHECK(run_once(run).answer == 8);
        max_units = 4;
        CHECK(run_once(run).answer == 1);
        CHECK(text == u8"only");
    }
}

TEST_CASE("Reading a text URI item leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        current->clip_text_missing = true;
        current->mime = "text/plain";
        return luil::android::read_text_from_clipboard(env, object(), true, luil::default_max_paste_units).has_value() ? 1 : 0;
    };
    const outcome success { run_once(run) };
    CHECK(success.answer == 1);
    CHECK(success.state.popped == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("An image URI item reads as no text and leaves no pending exception", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        current->clip_text_missing = true;
        return luil::android::read_text_from_clipboard(env, object(), true, luil::default_max_paste_units).has_value() ? 1 : 0;
    };
    const outcome success { run_once(run) };
    CHECK(success.answer == 0);
    CHECK(success.state.popped == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("Reading clipboard data leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        const luil::clipboard_data data { luil::android::read_clipboard_data(env, object(), luil::default_max_paste_units) };
        const bool has_image { data.image != nullptr && data.image->size() == 4 };
        return (data.text.empty() ? 0 : 1) + (data.html.empty() ? 0 : 2) + (has_image ? 4 : 0);
    };
    const outcome success { run_once(run) };
    // 글, 그 항목의 HTML, 그림 URI의 네 바이트를 다 읽는 길이다.
    CHECK(success.answer == 7);
    CHECK(success.state.void_calls == 1);
    CHECK(success.state.popped == success.state.pushed);
    check_clean_failure_points(run, success);
}

TEST_CASE("Clipboard data over the limit answers its length without text or HTML", "[android][clipboard_limit][jni_order]")
{
    const auto run = [](JNIEnv& env)
    {
        const luil::clipboard_data data { luil::android::read_clipboard_data(env, object(), 4) };
        CHECK(data.text.empty());
        CHECK(data.html.empty());
        const bool has_image { data.image != nullptr && data.image->size() == 4 };
        return (data.text_too_large && data.text_units == 5 ? 1 : 0) + (has_image ? 2 : 0);
    };
    const outcome over { run_once(run) };
    // 그림은 상한과 상관없이 온다. 네이티브로 옮긴 글은 그림의 형식 하나다.
    CHECK(over.answer == 3);
    CHECK(over.state.texts_copied == 1);
    CHECK(over.state.popped == over.state.pushed);

    const auto accept = [](JNIEnv& env)
    {
        const luil::clipboard_data data { luil::android::read_clipboard_data(env, object(), 5) };
        return data.text.empty() == false && data.text_too_large == false && data.text_units == 0 ? 1 : 0;
    };
    CHECK(run_once(accept).answer == 1);
    for (int point { 1 }; point <= over.state.calls; ++point)
    {
        INFO("failure point " << point);
        check_clean(run_once(run, point), point);
    }
}

TEST_CASE("A clipboard image stream is closed when its read buffer cannot be made", "[android][jni_order]")
{
    const auto read = [](JNIEnv& env)
    {
        return luil::android::read_clipboard_data(env, object(), luil::default_max_paste_units).image != nullptr ? 1 : 0;
    };
    const outcome success { run_once(read) };
    REQUIRE(success.answer == 1);
    REQUIRE(success.state.void_calls == 1);
    const int buffer_call { success.state.byte_array_call };
    REQUIRE(buffer_call > 0);

    SECTION("The buffer call throws")
    {
        const outcome failing { run_once(read, buffer_call) };
        CHECK(failing.answer == 0);
        CHECK(failing.state.void_calls == 1);
        check_clean(failing, buffer_call);
    }
    SECTION("The buffer call throws and so does closing")
    {
        const outcome failing { run_once(read, buffer_call, buffer_call + 1) };
        CHECK(failing.answer == 0);
        check_clean(failing, buffer_call);
    }
    SECTION("The buffer call returns null without an exception")
    {
        const auto run = [&read](JNIEnv& env)
        {
            current->byte_array_missing = true;
            return read(env);
        };
        const outcome failing { run_once(run) };
        CHECK(failing.answer == 0);
        CHECK(failing.state.void_calls == 1);
        check_clean(failing, buffer_call);
    }
}

TEST_CASE("WebSocket JNI checks every lookup before loading the next member", "[android][websocket][jni_order]")
{
    const fake_vm_scope vm {};
    capture_app_context();
    const auto run = [](JNIEnv&) {
        const auto transport { luil::net::make_android_websocket_transport() };
        luil::net::http_error error {};
        return transport->open({ .url = u8"ws://test.invalid/" }, 1, error) ? 1 : 0;
    };
    const auto success { run_once(run) };
    REQUIRE(success.answer == 1);
    check_clean_failure_points(run, success);
}

TEST_CASE("Android WebSocket keeps Close separate from the data limit and clears JNI failures", "[android][websocket][jni_order]")
{
    using namespace luil::net;
    const fake_vm_scope vm {};
    capture_app_context();
    fake_env scope {};
    current->websocket_frame = std::vector<jbyte> { 8, 3, -24 };
    bool clean { false };
    bool too_large { false };
    std::u8string reason {};
    SECTION("Close 1000")
    {
        clean = true;
    }
    SECTION("Close 1000 with reason")
    {
        clean = true;
        current->websocket_frame->push_back('a');
        reason = u8"a";
    }
    SECTION("two data bytes exceed the limit")
    {
        too_large = true;
        current->websocket_frame = std::vector<jbyte> { 2, 1, 2 };
    }
    SECTION("the transport reports a message over the limit")
    {
        too_large = true;
        current->websocket_frame = std::vector<jbyte> { 16 };
    }
    SECTION("unknown opcode with more bytes than the limit")
    {
        current->websocket_frame = std::vector<jbyte> { 3, 1, 2 };
    }
    SECTION("missing opcode")
    {
        current->websocket_frame->clear();
    }
    SECTION("invalid close reason")
    {
        current->websocket_frame->push_back(-1);
    }
    SECTION("invalid close code")
    {
        current->websocket_frame = std::vector<jbyte> { 8, 3, -18 };
    }
    SECTION("open method not found")
    {
        current->bad_open_signature = true;
    }
    SECTION("allocation failure during close reply")
    {
        current->fail_allocation = true;
    }
    std::mutex mutex {};
    std::condition_variable changed {};
    std::vector<websocket_event> closed {};
    websocket_client_config config {};
    config.max_message_bytes = 1;
    config.deliver = [&](websocket_event event) {
        if (event.kind != websocket_event_kind::closed)
            return;
        const std::scoped_lock lock { mutex };
        closed.push_back(std::move(event));
        changed.notify_all();
    };
    std::u8string error {};
    const auto client { websocket_client::create({ .url = u8"ws://test.invalid/" }, std::move(config), error) };
    REQUIRE(client != nullptr);
    {
        std::unique_lock lock { mutex };
        REQUIRE(changed.wait_for(lock, std::chrono::seconds { 3 }, [&] { return closed.empty() == false; }));
    }
    client->stop();
    REQUIRE(closed.size() == 1u);
    CHECK(closed.front().error.empty() == clean);
    CHECK(closed.front().close_code == (clean ? 1000 : 1006));
    CHECK(closed.front().close_reason == reason);
    CHECK((closed.front().error.kind == http_error_kind::body_too_large) == too_large);
    if (too_large)
        CHECK((closed.front().error.message == u8"WebSocket message exceeds its limit."));
    CHECK_FALSE(scope.state().pending);
    CHECK(scope.state().calls_while_pending == 0);
    CHECK(scope.state().null_method_calls == 0);
    CHECK(scope.state().popped == scope.state().pushed);
    if (scope.state().fail_allocation)
        CHECK(scope.state().byte_array_call > 0);
}

TEST_CASE("Android WebSocket reports the null answer of its transport as timed out", "[android][websocket][jni_order]")
{
    using namespace luil::net;
    const fake_vm_scope vm {};
    capture_app_context();
    fake_env scope {};
    SECTION("opening")
    {
        current->null_call = "open";
    }
    SECTION("receiving")
    {
        current->null_call = "receive";
    }
    std::mutex mutex {};
    std::condition_variable changed {};
    std::vector<websocket_event> closed {};
    websocket_client_config config {};
    config.deliver = [&](websocket_event event) {
        if (event.kind != websocket_event_kind::closed)
            return;
        const std::scoped_lock lock { mutex };
        closed.push_back(std::move(event));
        changed.notify_all();
    };
    std::u8string error {};
    const auto client { websocket_client::create({ .url = u8"ws://test.invalid/" }, std::move(config), error) };
    REQUIRE(client != nullptr);
    {
        std::unique_lock lock { mutex };
        REQUIRE(changed.wait_for(lock, std::chrono::seconds { 3 }, [&] { return closed.empty() == false; }));
    }
    client->stop();
    REQUIRE(closed.size() == 1u);
    CHECK(closed.front().error.kind == http_error_kind::timed_out);
    CHECK(closed.front().close_code == 1006);
    CHECK_FALSE(scope.state().pending);
    CHECK(scope.state().calls_while_pending == 0);
    CHECK(scope.state().popped == scope.state().pushed);
}

TEST_CASE("Android WebSocket says why opening failed and names the Java transport only when its class is missing", "[android][websocket][jni_order]")
{
    using namespace luil::net;
    const fake_vm_scope vm {};
    capture_app_context();
    http_error error {};
    const auto run = [&error](JNIEnv&) {
        // 예외의 `toString`이 주는 글이다.
        current->clip_text = u"java.io.IOException: refused";
        const auto transport { make_android_websocket_transport() };
        error = {};
        return transport->open({ .url = u8"ws://test.invalid/" }, 1, error) ? 1 : 0;
    };
    const auto success { run_once(run) };
    REQUIRE(success.answer == 1);

    int missing_class { 0 };
    int rejected { 0 };
    // 지점 1은 틀을 여는 호출이라 예외의 글이 없다. 뒤쪽의 지점은 `open`이 돌아온 뒤의 정리라 실패가 아니다.
    for (int point { 2 }; point <= success.state.calls; ++point)
    {
        INFO("failure point " << point);
        const auto failing { run_once(run, point) };
        check_clean(failing, point);
        if (failing.answer == 1)
            continue;
        // 가짜 환경은 모든 예외를 `ProtocolException`으로 답한다. Java의 `open`이 던진 지점 하나만 거절로 읽어야 한다.
        if (error.kind == http_error_kind::cannot_connect)
        {
            ++rejected;
            CHECK((error.message == u8"WebSocket upgrade was rejected."));
        }
        else
        {
            CHECK(error.kind == http_error_kind::system_error);
            CHECK(error.message.find(u8"java.io.IOException: refused") != std::u8string::npos);
            if (error.message.find(u8"Include the luil Java transport in the APK.") != std::u8string::npos)
                ++missing_class;
        }

        // 종류를 가르고 까닭을 읽는 호출이 또 실패해도 예외가 남지 않는다. 글을 읽는 데 다섯 번 부른다 (클래스, 메서드,
        // `toString`, 길이, 글자).
        for (int second { point + 1 }; second <= point + 5; ++second)
        {
            INFO("second failure point " << second);
            check_clean(run_once(run, point, second), point);
        }
    }
    CHECK(missing_class == 1);
    CHECK(rejected == 1);
}

TEST_CASE("Android WebSocket keeps its reader and writer threads attached to the JVM", "[android][websocket][jni_order]")
{
    using namespace luil::net;
    const fake_vm_scope vm {};
    capture_app_context();
    fake_env scope {};
    // 한 바이트의 binary 메시지다.
    current->websocket_frame = std::vector<jbyte> { 2, 1 };
    const auto transport { make_android_websocket_transport() };
    const detached_threads detached {};
    // 가짜 환경은 한 번에 한 thread만 쓴다. 각 thread를 끝낸 뒤 센다.
    int received { 0 };
    std::thread reader {
        [&transport, &received]
        {
            http_error error {};
            if (transport->open({ .url = u8"ws://test.invalid/" }, 1, error) == false)
                return;
            for (int index { 0 }; index < 3; ++index)
            {
                websocket_packet packet {};
                if (transport->receive(packet, 1, error))
                    ++received;
            }
        }
    };
    reader.join();
    CHECK(received == 3);
    CHECK(attach_count == 1);
    CHECK(detach_count == 1);

    int sent { 0 };
    std::thread writer {
        [&transport, &sent]
        {
            const std::uint8_t bytes[] { 1 };
            http_error error {};
            for (int index { 0 }; index < 3; ++index)
            {
                if (transport->send(bytes, false, error))
                    ++sent;
            }
            if (transport->close(1000, u8"", error))
                ++sent;
        }
    };
    writer.join();
    CHECK(sent == 4);
    CHECK(attach_count == 2);
    CHECK(detach_count == 2);

    // `shutdown`은 앱의 thread도 부른다. 그 thread는 붙여 두지 않아 thread가 끝나기 전에 이미 떼어져 있다.
    int detached_after_shutdown { 0 };
    std::thread closer {
        [&transport, &detached_after_shutdown]
        {
            transport->shutdown();
            detached_after_shutdown = detach_count;
        }
    };
    closer.join();
    CHECK(detached_after_shutdown == 3);
    CHECK(attach_count == 3);
}

TEST_CASE("Opening a URL leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    const fake_vm_scope vm {};
    capture_app_context();
    const auto run = [](JNIEnv&)
    {
        return luil::open_url(u8"https://example.com/").ok() ? 1 : 0;
    };
    const outcome success { run_once(run) };
    CHECK(success.answer == 1);
    CHECK(success.state.void_calls == 1);
    CHECK(success.state.popped == 1);
    check_failure_points(run, success, 0);
}

TEST_CASE("A URL no app can open answers not found without a pending exception", "[android][jni_order]")
{
    const fake_vm_scope vm {};
    capture_app_context();
    const auto run = [](JNIEnv&)
    {
        return static_cast<int>(luil::open_url(u8"https://example.com/").status);
    };
    const outcome success { run_once(run) };
    REQUIRE(success.answer == static_cast<int>(luil::platform_status::ok));
    // 마지막 호출이 `startActivity`다. 그 예외를 거둔 뒤에 `ActivityNotFoundException`을 찾는다.
    const int start_activity { success.state.calls };
    const outcome not_found { run_once(run, start_activity) };
    CHECK(not_found.answer == static_cast<int>(luil::platform_status::not_found));
    check_clean(not_found, start_activity);
    // 예외 종류를 찾는 호출마저 실패해도 예외가 남지 않는다.
    const outcome unknown { run_once(run, start_activity, start_activity + 1) };
    CHECK(unknown.answer == static_cast<int>(luil::platform_status::failed));
    check_clean(unknown, start_activity);
}

TEST_CASE("Storing a secret with an existing key leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    const fake_vm_scope vm {};
    const secret_folder folder {};
    const auto run = [](JNIEnv&)
    {
        return store_sample();
    };
    const outcome success { run_once(run) };
    CHECK(success.answer == 1);
    CHECK(success.state.popped == 1);
    CHECK(folder.stored_files() == 1);
    check_secret_failure_points(run, success);
}

TEST_CASE("A secret survives a buffered write that fails on close", "[android][secret]")
{
    const std::filesystem::path full_device { "/dev/full" };
    if (std::filesystem::is_character_file(full_device) == false)
        SKIP("This device does not have /dev/full.");
    const fake_vm_scope vm {};
    const secret_folder folder {};
    const auto run = [](JNIEnv&)
    {
        return static_cast<int>(luil::store_secret(u8"service", u8"name", sample_secret).status);
    };
    REQUIRE(run_once(run).answer == static_cast<int>(luil::secret_store_status::ok));
    REQUIRE(folder.stored_files() == 1);
    const std::filesystem::path target { std::filesystem::directory_iterator { folder.directory() }->path() };
    const auto read_bytes = [](const std::filesystem::path& path)
    {
        std::ifstream file { path, std::ios::binary };
        REQUIRE(file.is_open());
        return std::vector<char> { std::istreambuf_iterator<char> { file }, std::istreambuf_iterator<char> {} };
    };
    const auto saved { read_bytes(target) };
    std::filesystem::path temporary { target };
    temporary += ".tmp";
    // 아주 짧은 쓰기는 버퍼에서 성공한 뒤 닫으면서 ENOSPC를 받는다.
    std::filesystem::create_symlink(full_device, temporary);
    {
        std::ofstream probe { temporary, std::ios::binary | std::ios::trunc };
        probe.put('x');
        if (probe.good() == false)
            SKIP("This device cannot buffer writes to /dev/full.");
        probe.close();
        REQUIRE_FALSE(probe.good());
    }

    CHECK(run_once(run).answer == static_cast<int>(luil::secret_store_status::failed));
    CHECK(std::filesystem::symlink_status(temporary).type() == std::filesystem::file_type::not_found);
    REQUIRE(std::filesystem::is_regular_file(std::filesystem::symlink_status(target)));
    CHECK(read_bytes(target) == saved);
}

TEST_CASE("Storing a secret that creates its key leaves no pending exception when any JNI call fails", "[android][jni_order]")
{
    const fake_vm_scope vm {};
    const secret_folder folder {};
    const auto run = [](JNIEnv&)
    {
        current->key_missing = true;
        return store_sample();
    };
    const outcome success { run_once(run) };
    CHECK(success.answer == 1);
    CHECK(success.state.popped == 1);
    CHECK(folder.stored_files() == 1);
    check_secret_failure_points(run, success);
}

TEST_CASE("A secret with names too long for a file name is stored, loaded and erased", "[android][secret]")
{
    const fake_vm_scope vm {};
    const secret_folder folder {};
    const std::u8string service(200, u8's');
    const std::u8string name(200, u8'n');
    const auto store = [&service, &name](JNIEnv&)
    {
        return static_cast<int>(luil::store_secret(service, name, sample_secret).status);
    };
    REQUIRE(run_once(store).answer == static_cast<int>(luil::secret_store_status::ok));
    CHECK(folder.stored_files() == 1);
    const auto load = [&service, &name](JNIEnv&)
    {
        std::vector<std::uint8_t> secret {};
        return static_cast<int>(luil::load_secret(service, name, secret).status);
    };
    CHECK(run_once(load).answer == static_cast<int>(luil::secret_store_status::ok));
    const auto erase = [&service, &name](JNIEnv&)
    {
        return static_cast<int>(luil::erase_secret(service, name).status);
    };
    CHECK(run_once(erase).answer == static_cast<int>(luil::secret_store_status::ok));
    CHECK(folder.stored_files() == 0);
}

TEST_CASE("Loading a secret leaves no pending exception and keeps the file when any JNI call fails", "[android][jni_order]")
{
    const fake_vm_scope vm {};
    const secret_folder folder {};
    const auto store = [](JNIEnv&)
    {
        return store_sample();
    };
    REQUIRE(run_once(store).answer == 1);
    const auto run = [&folder](JNIEnv&)
    {
        std::vector<std::uint8_t> secret {};
        const bool opened { luil::load_secret(u8"service", u8"name", secret).status == luil::secret_store_status::ok };
        // 실패를 "키가 없다"로 읽으면 풀 수 있는 파일을 지운다. 파일이 남았는지까지 답에 넣는다.
        if (folder.stored_files() != 1)
            return -1;
        return opened && secret.size() == 16 ? 1 : 0;
    };
    const outcome success { run_once(run) };
    CHECK(success.answer == 1);
    CHECK(success.state.popped == 1);
    check_secret_failure_points(run, success);
}

TEST_CASE("Loading a secret whose key is gone removes the file and answers not found", "[android][jni_order]")
{
    const fake_vm_scope vm {};
    const secret_folder folder {};
    const auto store = [](JNIEnv&)
    {
        return store_sample();
    };
    REQUIRE(run_once(store).answer == 1);
    const auto run = [](JNIEnv&)
    {
        current->key_missing = true;
        std::vector<std::uint8_t> secret {};
        return luil::load_secret(u8"service", u8"name", secret).status == luil::secret_store_status::not_found ? 1 : 0;
    };
    const outcome gone { run_once(run) };
    CHECK(gone.answer == 1);
    CHECK(gone.state.calls_while_pending == 0);
    CHECK(folder.stored_files() == 0);
}

// 예외 없는 null도 오류로 적히는지 본다. 오류 없는 null 키는 "키가 없다"로 읽혀 파일이 지워지고, 그 밖의 null은 빈 글의 실패가 된다.
namespace {
    constexpr int secret_empty_failure { -1 };
    constexpr int secret_failed { 0 };
    constexpr int secret_done { 1 };
    constexpr int secret_file_removed { 2 };

    [[nodiscard]] int answer_of(const luil::secret_store_result& result)
    {
        if (result.status == luil::secret_store_status::ok)
            return secret_done;
        return result.error.empty() ? secret_empty_failure : secret_failed;
    }

    void check_null_clean(const outcome& nulled)
    {
        CHECK_FALSE(nulled.state.pending);
        CHECK(nulled.state.calls_while_pending == 0);
        CHECK(nulled.state.popped == nulled.state.pushed);
    }
}

TEST_CASE("Loading a secret removes the file only when getKey itself answers null", "[android][jni_order]")
{
    const fake_vm_scope vm {};
    const secret_folder folder {};
    const auto store = [](JNIEnv&)
    {
        return store_sample();
    };
    REQUIRE(run_once(store).answer == 1);
    const auto run = [&folder](JNIEnv&)
    {
        std::vector<std::uint8_t> secret {};
        const luil::secret_store_result result { luil::load_secret(u8"service", u8"name", secret) };
        return folder.stored_files() == 0 ? secret_file_removed : answer_of(result);
    };
    const outcome success { run_once(run) };
    REQUIRE(success.answer == secret_done);
    REQUIRE(success.state.get_key_call > 0);
    for (int point { 1 }; point <= success.state.calls; ++point)
    {
        INFO("null point " << point);
        // 앞 회차가 getKey 자리에서 지운 파일을 되돌린다.
        REQUIRE(run_once(store).answer == 1);
        const outcome nulled { run_once_null(run, point) };
        CHECK(nulled.answer != secret_empty_failure);
        CHECK((nulled.answer == secret_file_removed) == (point == success.state.get_key_call));
        check_null_clean(nulled);
    }
}

TEST_CASE("Storing a secret reports a reason when a JNI call answers null without an exception", "[android][jni_order]")
{
    const fake_vm_scope vm {};
    const secret_folder folder {};
    const bool key_missing { GENERATE(false, true) };
    const auto run = [key_missing](JNIEnv&)
    {
        current->key_missing = key_missing;
        return answer_of(luil::store_secret(u8"service", u8"name", sample_secret));
    };
    const outcome success { run_once(run) };
    REQUIRE(success.answer == secret_done);
    for (int point { 1 }; point <= success.state.calls; ++point)
    {
        INFO("null point " << point);
        const outcome nulled { run_once_null(run, point) };
        CHECK(nulled.answer != secret_empty_failure);
        check_null_clean(nulled);
    }
}

TEST_CASE("A local frame that cannot open clears the exception it left", "[android][jni_order]")
{
    fake_env failing { 1 };
    {
        const luil::android::jni_local_frame frame { failing.env() };
        CHECK_FALSE(frame.pushed());
        // 틀을 얻지 못하면 `OutOfMemoryError`가 남는다. 호출부가 `pushed()`만 보고 돌아가도 예외가 남지 않아야 한다.
        CHECK_FALSE(failing.state().pending);
    }
    CHECK(failing.state().calls == 1);
    CHECK(failing.state().pushed == 0);
    CHECK(failing.state().popped == 0);
    CHECK(failing.state().calls_while_pending == 0);
}

TEST_CASE("A local frame that opens is popped once and leaves no exception", "[android][jni_order]")
{
    fake_env opening {};
    {
        const luil::android::jni_local_frame frame { opening.env() };
        CHECK(frame.pushed());
        CHECK_FALSE(opening.state().pending);
        CHECK(opening.state().popped == 0);
    }
    CHECK(opening.state().pushed == 1);
    CHECK(opening.state().popped == 1);
}

// HTTP client는 표를 받은 뒤 자기 thread에서 JNI를 부른다. 그 동안 test thread는 답을 기다리기만 하므로 가짜 환경을 한 thread씩 쓴다.
//  - pump thread는 끊을 요청이 있을 때만 JNI를 부른다. 이 test에는 취소도 마감도 없다.
//  - 진짜 전송은 JVM 안의 http_client_tests.cpp가 재고, 여기서는 호출 하나가 실패할 때의 흐름만 본다.
namespace {
    // 답을 받지 못했거나 표를 얻지 못했다.
    constexpr int http_no_answer { -2 };
    // 오류 없이 답했는데 몸이 비었다. 실패가 빈 몸의 성공으로 읽히는 자리다.
    constexpr int http_lost_body { -1 };
    constexpr int http_failed { 0 };
    constexpr int http_answered { 1 };

    [[nodiscard]] luil::net::http_request get_request()
    {
        luil::net::http_request request {};
        // 평문 주소라 앱 정책을 묻는 길까지 지난다.
        request.url = u8"http://example.com/";
        return request;
    }

    [[nodiscard]] luil::net::http_request post_request()
    {
        luil::net::http_request request {};
        request.url = u8"https://example.com/";
        request.method = luil::net::http_method::post;
        request.body = { 1, 2, 3, 4 };
        return request;
    }

    // 요청 하나를 끝까지 몬다. 가짜의 몸은 네 바이트다.
    [[nodiscard]] int exchange(luil::net::http_request request)
    {
        std::mutex guard {};
        std::condition_variable arrived {};
        std::optional<luil::net::http_response> answer {};
        luil::net::http_client_config configuration {};
        configuration.deliver = [&guard, &arrived, &answer](luil::net::http_response response)
        {
            const std::lock_guard lock { guard };
            answer = std::move(response);
            arrived.notify_all();
        };
        std::u8string error {};
        const std::unique_ptr<luil::net::http_client> client { luil::net::http_client::create(std::move(configuration), error) };
        if (client == nullptr
            || client->send(std::move(request), error) == luil::net::http_ticket {})
            return http_no_answer;

        std::unique_lock lock { guard };
        const bool received { arrived.wait_for(lock, std::chrono::seconds { 30 }, [&answer] { return answer.has_value(); }) };
        lock.unlock();
        client->stop();
        if (received == false)
            return http_no_answer;
        if (answer->error.empty() == false)
            return http_failed;
        const bool body_arrived { answer->status_code == 200
            && answer->body.bytes != nullptr
            && answer->body.bytes->size() == 4
        };
        return body_arrived ? http_answered : http_lost_body;
    }

    // Java 클래스와 메서드는 프로세스에 한 번만 잡는다. 지점을 세기 전에 잡아 회차마다 같은 호출이 돌게 한다.
    template <typename Run>
    void load_http_classes(Run&& run)
    {
        REQUIRE(run_once(run).answer == http_answered);
    }

    // 실패 지점을 모두 친다. 답을 읽은 뒤의 실패(닫기)와 틀을 여는 호출은 답을 바꾸지 않으므로 답이 있어도 된다.
    template <typename Run>
    void check_http_failure_points(Run&& run)
    {
        load_http_classes(run);
        const outcome success { run_once(run) };
        CHECK(success.answer == http_answered);
        CHECK(success.state.calls_while_pending == 0);
        CHECK(success.state.popped == 1);
        for (int point { 1 }; point <= success.state.calls; ++point)
        {
            INFO("failure point " << point);
            const outcome failing { run_once(run, point) };
            CHECK((failing.answer == http_failed || failing.answer == http_answered));
            CHECK_FALSE(failing.state.pending);
            CHECK(failing.state.calls_while_pending == 0);
            CHECK(failing.state.popped == failing.state.pushed);
        }
    }
}

TEST_CASE("An HTTP GET leaves no pending exception and no empty success when any JNI call fails", "[android][jni_order]")
{
    const fake_vm_scope vm {};
    const auto run = [](JNIEnv&)
    {
        return exchange(get_request());
    };
    check_http_failure_points(run);
}

TEST_CASE("An HTTP POST leaves no pending exception and no empty success when any JNI call fails", "[android][jni_order]")
{
    const fake_vm_scope vm {};
    const auto run = [](JNIEnv&)
    {
        return exchange(post_request());
    };
    check_http_failure_points(run);
}

TEST_CASE("An HTTP transfer buffer that is null without an exception fails the request", "[android][jni_order]")
{
    const fake_vm_scope vm {};
    const auto load = [](JNIEnv&)
    {
        return exchange(get_request());
    };
    load_http_classes(load);

    SECTION("Reading the response")
    {
        const auto run = [](JNIEnv&)
        {
            current->byte_array_missing = true;
            return exchange(get_request());
        };
        CHECK(run_once(run).answer == http_failed);
    }
    SECTION("Sending the request body")
    {
        const auto run = [](JNIEnv&)
        {
            current->byte_array_missing = true;
            return exchange(post_request());
        };
        CHECK(run_once(run).answer == http_failed);
    }
}

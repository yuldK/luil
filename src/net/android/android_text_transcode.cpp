#include "luil/net/http_body.h"

#include "android/java_vm.h"
#include "luil/text/utf8_text.h"
#include "net/http_engine_rules.h"
#include "net/http_utf16_text.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>

namespace luil::net {
    namespace {
        // 별칭 묶음은 Windows의 변환 계약과 같은 문자 집합의 Java 이름으로 옮긴다. 그 밖의 이름은 그대로 묻는다.
        [[nodiscard]] std::string java_charset(const std::u8string_view charset)
        {
            switch (find_charset_family(charset))
            {
            case charset_family::korean:
                return "windows-949";
            case charset_family::japanese:
                return "windows-31j";
            case charset_family::latin1:
                return "windows-1252";
            case charset_family::other:
                break;
            }

            std::string name {};
            for (const char8_t byte : trimmed_charset(charset))
            {
                if (byte < 0x21u || byte > 0x7Eu)
                    return {};
                name.push_back(static_cast<char>(lower_ascii(byte)));
            }
            return name;
        }

        // JVM의 decoder를 JNI로 부른다. 먼저 엄격하게 옮기고, 깨진 바이트가 있으면 대체 문자로 바꿔 다시 옮기며
        // 그 사실을 `error`에 적는다 (글과 함께 돌려준다). 바이트 하나 때문에 글 전체를 버리지 않는다.
        // UTF-16은 여기에 오지 않는다. JVM이 없는 core test에서도 읽을 수 있게 C++로 옮긴다 (net/http_utf16_text.h).
        [[nodiscard]] std::u8string transcode_java(const std::span<const std::uint8_t> bytes, const std::u8string_view charset, std::u8string& error)
        {
            const std::string name { java_charset(charset) };
            if (name.empty() || bytes.size() > static_cast<std::size_t>(std::numeric_limits<jsize>::max()))
            {
                error = charset_error(u8"Unsupported charset or oversized body: ", charset, u8".");
                return {};
            }
            android::jni_thread_scope scope { "luil-charset" };
            JNIEnv* const env { scope.env() };
            if (env == nullptr)
            {
                error = charset_error(u8"The Java VM is unavailable for charset ", charset, u8".");
                return {};
            }
            if (env->PushLocalFrame(32) != JNI_OK)
            {
                env->ExceptionClear();
                error = u8"Failed to allocate charset decoder references.";
                return {};
            }
            struct frame_scope
            {
                JNIEnv* env;
                ~frame_scope()
                {
                    env->PopLocalFrame(nullptr);
                }
            };
            const frame_scope frame { env };
            // 예외가 난 뒤 다른 JNI 함수를 부르지 않도록 단계마다 확인한다.
            const auto failed = [&] {
                if (env->ExceptionCheck() == JNI_FALSE)
                    return false;
                env->ExceptionClear();
                return true;
            };
            std::u8string result {};
            bool replaced { false };
            const auto decode = [&]() -> bool {
                const jclass charset_class { env->FindClass("java/nio/charset/Charset") };
                if (failed() || charset_class == nullptr)
                    return false;
                const jmethodID for_name { env->GetStaticMethodID(charset_class, "forName", "(Ljava/lang/String;)Ljava/nio/charset/Charset;") };
                if (failed() || for_name == nullptr)
                    return false;
                const jstring label { env->NewStringUTF(name.c_str()) };
                if (failed() || label == nullptr)
                    return false;
                const jobject encoding { env->CallStaticObjectMethod(charset_class, for_name, label) };
                if (failed() || encoding == nullptr)
                    return false;
                const jmethodID new_decoder { env->GetMethodID(charset_class, "newDecoder", "()Ljava/nio/charset/CharsetDecoder;") };
                if (failed() || new_decoder == nullptr)
                    return false;
                const jobject decoder { env->CallObjectMethod(encoding, new_decoder) };
                if (failed() || decoder == nullptr)
                    return false;
                const jbyteArray data { env->NewByteArray(static_cast<jsize>(bytes.size())) };
                if (failed() || data == nullptr)
                    return false;
                if (bytes.empty() == false)
                    env->SetByteArrayRegion(data, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
                if (failed())
                    return false;
                const jclass buffer_class { env->FindClass("java/nio/ByteBuffer") };
                if (failed() || buffer_class == nullptr)
                    return false;
                const jmethodID wrap { env->GetStaticMethodID(buffer_class, "wrap", "([B)Ljava/nio/ByteBuffer;") };
                if (failed() || wrap == nullptr)
                    return false;
                const jobject buffer { env->CallStaticObjectMethod(buffer_class, wrap, data) };
                if (failed() || buffer == nullptr)
                    return false;
                const jclass decoder_class { env->FindClass("java/nio/charset/CharsetDecoder") };
                if (failed() || decoder_class == nullptr)
                    return false;
                const jmethodID convert { env->GetMethodID(decoder_class, "decode", "(Ljava/nio/ByteBuffer;)Ljava/nio/CharBuffer;") };
                if (failed() || convert == nullptr)
                    return false;
                jobject characters { env->CallObjectMethod(decoder, convert, buffer) };
                if (env->ExceptionCheck())
                {
                    // 깨진 입력만 다시 옮긴다. 그 밖의 실패(메모리 부족 따위)는 실패로 남는다.
                    const jthrowable thrown { env->ExceptionOccurred() };
                    env->ExceptionClear();
                    const jclass coding_class { env->FindClass("java/nio/charset/CharacterCodingException") };
                    if (failed() || coding_class == nullptr || thrown == nullptr || env->IsInstanceOf(thrown, coding_class) == JNI_FALSE)
                        return false;
                    const jclass action_class { env->FindClass("java/nio/charset/CodingErrorAction") };
                    if (failed() || action_class == nullptr)
                        return false;
                    const jfieldID replace_field { env->GetStaticFieldID(action_class, "REPLACE", "Ljava/nio/charset/CodingErrorAction;") };
                    if (failed() || replace_field == nullptr)
                        return false;
                    const jobject replace { env->GetStaticObjectField(action_class, replace_field) };
                    if (failed() || replace == nullptr)
                        return false;
                    for (const char* const setter : { "onMalformedInput", "onUnmappableCharacter" })
                    {
                        const jmethodID set_action { env->GetMethodID(decoder_class, setter, "(Ljava/nio/charset/CodingErrorAction;)Ljava/nio/charset/CharsetDecoder;") };
                        if (failed() || set_action == nullptr)
                            return false;
                        static_cast<void>(env->CallObjectMethod(decoder, set_action, replace));
                        if (failed())
                            return false;
                    }
                    // 앞의 시도가 buffer의 자리를 옮겼으므로 새로 감싼다.
                    const jobject again { env->CallStaticObjectMethod(buffer_class, wrap, data) };
                    if (failed() || again == nullptr)
                        return false;
                    characters = env->CallObjectMethod(decoder, convert, again);
                    replaced = true;
                }
                if (failed() || characters == nullptr)
                    return false;
                const jclass object_class { env->FindClass("java/lang/Object") };
                if (failed() || object_class == nullptr)
                    return false;
                const jmethodID to_string { env->GetMethodID(object_class, "toString", "()Ljava/lang/String;") };
                if (failed() || to_string == nullptr)
                    return false;
                const auto value { static_cast<jstring>(env->CallObjectMethod(characters, to_string)) };
                if (failed() || value == nullptr)
                    return false;
                const jsize length { env->GetStringLength(value) };
                const jchar* const units { env->GetStringChars(value, nullptr) };
                if (failed() || units == nullptr)
                    return false;
                struct string_scope
                {
                    JNIEnv* env;
                    jstring value;
                    const jchar* units;
                    ~string_scope()
                    {
                        env->ReleaseStringChars(value, units);
                    }
                };
                const string_scope characters_scope { env, value, units };
                for (jsize index { 0 }; index < length; ++index)
                {
                    char32_t codepoint { units[index] };
                    if (codepoint >= 0xD800u && codepoint <= 0xDBFFu && index + 1 < length)
                    {
                        if (units[index + 1] < 0xDC00u || units[index + 1] > 0xDFFFu)
                            return false;
                        codepoint = 0x10000u + ((codepoint - 0xD800u) << 10u) + (units[++index] - 0xDC00u);
                    }
                    else if (codepoint >= 0xD800u && codepoint <= 0xDFFFu)
                        return false;
                    result += text::utf8_encode(codepoint);
                }
                return true;
            };
            if (decode() == false)
            {
                error = charset_error(u8"Unsupported charset or invalid byte sequence for '", charset, u8"'.");
                return {};
            }
            if (replaced)
                error = lossy_charset_note(charset);
            return result;
        }
    }

    // UTF-8은 몸 판정, UTF-16은 직접 변환, 나머지는 Android의 CharsetDecoder가 맡는다. 모두 옮겼으면 `error`를 건드리지
    // 않는다 (`http_text_transcoder`).
    http_text_transcoder codepage_text_transcoder()
    {
        return [](const std::span<const std::uint8_t> bytes, const std::u8string_view charset, std::u8string& error) -> std::u8string {
            const utf16_order order { find_utf16_order(charset) };
            if (order == utf16_order::none)
                return transcode_java(bytes, charset, error);
            if (bytes.empty())
                return {};
            return transcode_utf16(bytes, order, charset, error);
        };
    }
}

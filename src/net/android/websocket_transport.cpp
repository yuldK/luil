#include "net/websocket_transport.h"

#include "android/java_vm.h"
#include "luil/text/utf8_text.h"

#include <cstddef>
#include <mutex>
#include <string>
#include <string_view>

namespace luil::net {
    namespace {
        // 받는 thread와 보내는 thread는 끝날 때까지 JVM에 붙여 둔다. 호출마다 붙였다 떼면 메시지마다 Java `Thread`가
        // 생기고 버려진다.
        //  - thread의 첫 호출에서 붙고 thread가 끝날 때 뗀다. `JNIEnv`는 여기서 꺼내 두지 않고 호출마다 묻는다.
        //  - 앱의 thread도 부르는 `shutdown`과 소멸자는 쓰지 않는다. 앱의 thread를 붙인 채로 남기지 않는다.
        void keep_thread_attached(const char* const thread_name) noexcept
        {
            thread_local const android::jni_thread_scope attachment { thread_name };
        }

        class android_websocket final : public websocket_transport
        {
        public:
            ~android_websocket() override
            {
                shutdown();
                android::jni_thread_scope scope {};
                if (auto* env { scope.env() }; env != nullptr)
                {
                    if (object_ != nullptr)
                        env->DeleteGlobalRef(object_);
                    if (class_ != nullptr)
                        env->DeleteGlobalRef(class_);
                }
            }

            bool open(const websocket_request& request, const std::size_t limit, http_error& error) override
            {
                keep_thread_attached("luil-websocket-read");
                android::jni_thread_scope scope {};
                auto* env { scope.env() };
                if (env == nullptr)
                    return fail(error);
                android::jni_local_frame frame { *env, 32 };
                if (frame.pushed() == false)
                    return fail(error);
                {
                    const std::scoped_lock lock { mutex_ };
                    if (stopped_)
                        return fail(error);
                    const auto context { android::application_context() };
                    if (context == nullptr)
                        return fail(error);
                    const auto context_class { env->GetObjectClass(context) };
                    if (raised(*env) || context_class == nullptr)
                        return fail(*env, error);
                    const auto loader_method { env->GetMethodID(context_class, "getClassLoader", "()Ljava/lang/ClassLoader;") };
                    if (raised(*env) || loader_method == nullptr)
                        return fail(*env, error);
                    const auto loader { env->CallObjectMethod(context, loader_method) };
                    if (raised(*env) || loader == nullptr)
                        return fail(*env, error);
                    const auto loader_class { env->FindClass("java/lang/ClassLoader") };
                    if (raised(*env) || loader_class == nullptr)
                        return fail(*env, error);
                    const auto load { env->GetMethodID(loader_class, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") };
                    if (raised(*env) || load == nullptr)
                        return fail(*env, error);
                    const auto name { env->NewStringUTF("io.github.yuldk.luil.WebSocketTransport") };
                    if (raised(*env) || name == nullptr)
                        return fail(*env, error);
                    const auto local { env->CallObjectMethod(loader, load, name) };
                    if (raised(*env) || local == nullptr)
                        return fail(*env, error, u8"The Android WebSocket class was not found. Include the luil Java transport in the APK.");
                    class_ = static_cast<jclass>(env->NewGlobalRef(local));
                    if (raised(*env) || class_ == nullptr)
                        return fail(*env, error);
                    const auto constructor { env->GetMethodID(class_, "<init>", "()V") };
                    if (raised(*env) || constructor == nullptr)
                        return fail(*env, error);
                    open_ = env->GetMethodID(class_, "open", "(Ljava/lang/String;IILjava/lang/String;)Ljava/lang/String;");
                    if (raised(*env) || open_ == nullptr)
                        return fail(*env, error);
                    receive_ = env->GetMethodID(class_, "receive", "()[B");
                    if (raised(*env) || receive_ == nullptr)
                        return fail(*env, error);
                    send_ = env->GetMethodID(class_, "send", "([BZ)V");
                    if (raised(*env) || send_ == nullptr)
                        return fail(*env, error);
                    close_ = env->GetMethodID(class_, "close", "(I[B)V");
                    if (raised(*env) || close_ == nullptr)
                        return fail(*env, error);
                    shutdown_ = env->GetMethodID(class_, "shutdown", "()V");
                    if (raised(*env) || shutdown_ == nullptr)
                        return fail(*env, error);
                    const auto object { env->NewObject(class_, constructor) };
                    if (raised(*env) || object == nullptr)
                        return fail(*env, error);
                    object_ = env->NewGlobalRef(object);
                    if (raised(*env) || object_ == nullptr)
                        return fail(*env, error);
                }
                // URL은 URI 규칙대로 ASCII-escape한 값이다. Modified UTF-8의 보충 평면 차이를 피한다.
                for (const auto character : request.url)
                    if (character >= 128)
                        return fail(error);
                const auto url { env->NewStringUTF(reinterpret_cast<const char*>(request.url.c_str())) };
                if (raised(*env) || url == nullptr)
                    return fail(*env, error);
                // 헤더는 요청에 그대로 끼울 글 하나로 넘긴다. 공용 검사를 지나 ASCII뿐이라 Modified UTF-8과 같다.
                std::u8string block {};
                for (const http_header& header : request.headers)
                {
                    block += header.name;
                    block += u8": ";
                    block += header.value;
                    block += u8"\r\n";
                }
                const auto headers { env->NewStringUTF(reinterpret_cast<const char*>(block.c_str())) };
                if (raised(*env) || headers == nullptr)
                    return fail(*env, error);
                const auto selected { static_cast<jstring>(env->CallObjectMethod(object_, open_, url, static_cast<jint>(request.connect_timeout.count()), static_cast<jint>(limit), headers)) };
                if (raised(*env))
                    return fail_open(*env, error);
                // 전송부는 연결 시한을 넘기면 예외 대신 null을 돌려준다.
                if (selected == nullptr)
                    return timed_out(u8"The WebSocket connection timed out.", error);
                return read_subprotocol(*env, selected, error);
            }

            std::u8string subprotocol() const override
            {
                return subprotocol_;
            }

            bool receive(websocket_packet& packet, const std::size_t limit, http_error& error) override
            {
                keep_thread_attached("luil-websocket-read");
                android::jni_thread_scope scope {};
                auto* env { scope.env() };
                if (env == nullptr)
                    return fail(error);
                android::jni_local_frame frame { *env };
                if (frame.pushed() == false)
                    return fail(error);
                const auto data { static_cast<jbyteArray>(env->CallObjectMethod(object_, receive_)) };
                if (raised(*env))
                    return fail(*env, error);
                // 전송부는 keepalive에 답이 없어 끊었으면 예외 대신 null을 돌려준다.
                if (data == nullptr)
                    return timed_out(u8"The WebSocket peer stopped responding.", error);
                const auto length { env->GetArrayLength(data) };
                if (raised(*env) || length < 1)
                    return fail(*env, error);
                jbyte kind {};
                env->GetByteArrayRegion(data, 0, 1, &kind);
                if (raised(*env))
                    return fail(*env, error);
                // 전송부는 메시지가 한도를 넘으면 예외 대신 이 표지를 돌려준다.
                if (kind == message_too_large)
                    return too_large(error);
                // 종료 코드는 두 바이트다. 데이터가 한도까지 찼어도 종료 프레임은 별도로 받는다.
                const auto size { static_cast<std::size_t>(length - 1) };
                if (kind == 8)
                {
                    if (size == 1 || size > 125)
                        return fail(error);
                }
                else if (kind != 1 && kind != 2)
                    return fail(error);
                else if (size > limit)
                    return too_large(error);
                packet.bytes.resize(size);
                if (size != 0)
                {
                    env->GetByteArrayRegion(data, 1, length - 1, reinterpret_cast<jbyte*>(packet.bytes.data()));
                    if (raised(*env))
                        return fail(*env, error);
                }
                packet.text = kind == 1;
                packet.closed = kind == 8;
                if (packet.closed)
                {
                    packet.code = packet.bytes.size() < 2 ? 1005 : static_cast<std::uint16_t>((static_cast<unsigned>(packet.bytes[0]) << 8) | packet.bytes[1]);
                    if (packet.bytes.size() >= 2)
                        packet.bytes.erase(packet.bytes.begin(), packet.bytes.begin() + 2);
                }
                return true;
            }

            bool send(const std::span<const std::uint8_t> bytes, const bool text, http_error& error) override
            {
                return write(bytes, text ? 1 : 2, error);
            }

            bool close(const std::uint16_t code, const std::u8string_view reason, http_error& error) override
            {
                return write({ reinterpret_cast<const std::uint8_t*>(reason.data()), reason.size() }, code, error);
            }

            void shutdown() noexcept override
            {
                const std::scoped_lock lock { mutex_ };
                stopped_ = true;
                android::jni_thread_scope scope {};
                if (auto* env { scope.env() }; env != nullptr && object_ != nullptr && shutdown_ != nullptr)
                {
                    env->CallVoidMethod(object_, shutdown_);
                    (void)android::jni_failed(*env);
                }
            }

        private:
            // 고른 subprotocol을 옮긴다. ASCII가 아닌 글자는 token이 아닌 `?`로 두어 청한 것과 같아지지 않게 한다.
            bool read_subprotocol(JNIEnv& env, const jstring text, http_error& error)
            {
                std::u16string units {};
                if (read_units(env, text, units) == false)
                    return fail(env, error);
                subprotocol_.clear();
                for (const char16_t unit : units)
                    subprotocol_.push_back(unit < 0x80 ? static_cast<char8_t>(unit) : u8'?');
                return true;
            }

            bool write(const std::span<const std::uint8_t> bytes, const int kind, http_error& error)
            {
                keep_thread_attached("luil-websocket-write");
                android::jni_thread_scope scope {};
                auto* env { scope.env() };
                if (env == nullptr)
                    return fail(error);
                android::jni_local_frame frame { *env };
                if (frame.pushed() == false)
                    return fail(error);
                const auto data { env->NewByteArray(static_cast<jsize>(bytes.size())) };
                if (raised(*env) || data == nullptr)
                    return fail(*env, error);
                if (bytes.empty() == false)
                {
                    env->SetByteArrayRegion(data, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
                    if (raised(*env))
                        return fail(*env, error);
                }
                if (kind <= 2)
                    env->CallVoidMethod(object_, send_, data, static_cast<jboolean>(kind == 1));
                else
                    env->CallVoidMethod(object_, close_, static_cast<jint>(kind), data);
                return raised(*env) == false || fail(*env, error);
            }

            // 예외를 거두지 않고 났는지만 본다. 참이면 다른 JNI를 부르기 전에 `fail`이나 `fail_open`으로 돌아가고, 그쪽이
            // 예외를 거두며 까닭을 글로 옮긴다.
            [[nodiscard]] static bool raised(JNIEnv& env) noexcept
            {
                return env.ExceptionCheck() != JNI_FALSE;
            }

            // 걸린 예외를 꺼내고 거둔다. 예외가 남은 채로는 다른 JNI를 부를 수 없다. 예외가 없으면 null이다.
            [[nodiscard]] static jthrowable take_exception(JNIEnv& env) noexcept
            {
                if (raised(env) == false)
                    return nullptr;
                const jthrowable thrown { env.ExceptionOccurred() };
                env.ExceptionClear();
                return thrown;
            }

            // 예외의 `toString`이다. 클래스 이름과 글이 함께 든다. 읽지 못하면 빈 글이다.
            [[nodiscard]] static std::u8string describe(JNIEnv& env, const jthrowable thrown)
            {
                const auto type { env.FindClass("java/lang/Object") };
                if (android::jni_failed(env) || type == nullptr)
                    return {};
                const auto to_string { env.GetMethodID(type, "toString", "()Ljava/lang/String;") };
                if (android::jni_failed(env) || to_string == nullptr)
                    return {};
                const auto text { static_cast<jstring>(env.CallObjectMethod(thrown, to_string)) };
                if (android::jni_failed(env) || text == nullptr)
                    return {};
                std::u16string units {};
                if (read_units(env, text, units) == false)
                {
                    env.ExceptionClear();
                    return {};
                }
                // 짝 없는 surrogate는 대체 문자가 된다. 글은 Java와 서버에서 온 것이라 온전하다고 믿지 않는다.
                std::u8string result {};
                for (std::size_t index { 0 }; index < units.size(); ++index)
                {
                    char32_t codepoint { units[index] };
                    const char32_t next { index + 1u < units.size() ? units[index + 1u] : u'\0' };
                    if (codepoint >= 0xD800u && codepoint <= 0xDBFFu && next >= 0xDC00u && next <= 0xDFFFu)
                    {
                        codepoint = 0x10000u + ((codepoint - 0xD800u) << 10u) + (next - 0xDC00u);
                        ++index;
                    }
                    else if (codepoint >= 0xD800u && codepoint <= 0xDFFFu)
                        codepoint = text::utf8_replacement_character;
                    result += text::utf8_encode(codepoint);
                }
                return result;
            }

            // Java 문자열의 UTF-16을 옮긴다. 거짓이면 예외가 남아 있을 수 있다.
            [[nodiscard]] static bool read_units(JNIEnv& env, const jstring text, std::u16string& units)
            {
                const auto length { env.GetStringLength(text) };
                if (raised(env) || length < 0)
                    return false;
                units.assign(static_cast<std::size_t>(length), u'\0');
                if (length != 0)
                    env.GetStringRegion(text, 0, length, reinterpret_cast<jchar*>(units.data()));
                return raised(env) == false;
            }

            static bool timed_out(const std::u8string_view message, http_error& error)
            {
                error = { .kind = http_error_kind::timed_out, .message = std::u8string { message } };
                return false;
            }

            // 메시지가 한도를 넘었다. 다른 플랫폼과 같은 종류와 글로 알린다.
            static bool too_large(http_error& error)
            {
                error = { .kind = http_error_kind::body_too_large, .message = u8"WebSocket message exceeds its limit." };
                return false;
            }

            // Java `WebSocketTransport.TOO_LARGE`와 같은 값이다.
            static constexpr jbyte message_too_large { 16 };
            static constexpr std::u8string_view operation_failed { u8"Android WebSocket operation failed." };

            // Java를 부르지 못했거나 Java의 답이 틀을 어긴 실패다. 걸린 예외가 없을 때 쓴다.
            static bool fail(http_error& error)
            {
                error = { .kind = http_error_kind::system_error, .message = std::u8string { operation_failed } };
                return false;
            }

            // JNI 호출이 실패했다. 걸린 예외가 있으면 거두고 그 클래스 이름과 글을 뒤에 붙인다.
            static bool fail(JNIEnv& env, http_error& error, const std::u8string_view what = operation_failed)
            {
                return fail(env, take_exception(env), error, what);
            }

            static bool fail(JNIEnv& env, const jthrowable thrown, http_error& error, const std::u8string_view what)
            {
                error = { .kind = http_error_kind::system_error, .message = std::u8string { what } };
                if (thrown == nullptr)
                    return false;
                if (const std::u8string reason { describe(env, thrown) }; reason.empty() == false)
                {
                    error.message += u8" (";
                    error.message += reason;
                    error.message += u8")";
                }
                return false;
            }

            // Java의 `open`이 던졌다. 101이 아닌 답은 다른 플랫폼과 같은 종류와 글로 알린다. 전송부는 그 답에만
            // `ProtocolException`을 던진다.
            static bool fail_open(JNIEnv& env, http_error& error)
            {
                const jthrowable thrown { take_exception(env) };
                const auto rejected { env.FindClass("java/net/ProtocolException") };
                if (android::jni_failed(env) == false && rejected != nullptr && thrown != nullptr && env.IsInstanceOf(thrown, rejected) != JNI_FALSE)
                {
                    error = { .kind = http_error_kind::cannot_connect, .message = u8"WebSocket upgrade was rejected." };
                    return false;
                }
                return fail(env, thrown, error, operation_failed);
            }

            std::mutex mutex_ {};
            std::u8string subprotocol_ {};
            bool stopped_ { false };
            jobject object_ { nullptr };
            jclass class_ { nullptr };
            jmethodID open_ { nullptr };
            jmethodID receive_ { nullptr };
            jmethodID send_ { nullptr };
            jmethodID close_ { nullptr };
            jmethodID shutdown_ { nullptr };
        };
    }

#if defined(LUIL_TESTS_ANDROID_WEBSOCKET)
    // 공통 클라이언트의 전송 대역과 같은 시험 파일에 연결한다.
    std::unique_ptr<websocket_transport> make_android_websocket_transport()
#else
    std::unique_ptr<websocket_transport> make_websocket_transport()
#endif
    {
        return std::make_unique<android_websocket>();
    }
}

#include "net/websocket_transport.h"

#include "android/java_vm.h"

#include <mutex>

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
                    if (android::jni_failed(*env) || context_class == nullptr)
                        return fail(error);
                    const auto loader_method { env->GetMethodID(context_class, "getClassLoader", "()Ljava/lang/ClassLoader;") };
                    if (android::jni_failed(*env) || loader_method == nullptr)
                        return fail(error);
                    const auto loader { env->CallObjectMethod(context, loader_method) };
                    if (android::jni_failed(*env) || loader == nullptr)
                        return fail(error);
                    const auto loader_class { env->FindClass("java/lang/ClassLoader") };
                    if (android::jni_failed(*env) || loader_class == nullptr)
                        return fail(error);
                    const auto load { env->GetMethodID(loader_class, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") };
                    if (android::jni_failed(*env) || load == nullptr)
                        return fail(error);
                    const auto name { env->NewStringUTF("io.github.yuldk.luil.WebSocketTransport") };
                    if (android::jni_failed(*env) || name == nullptr)
                        return fail(error);
                    const auto local { env->CallObjectMethod(loader, load, name) };
                    if (android::jni_failed(*env) || local == nullptr)
                        return fail(error);
                    class_ = static_cast<jclass>(env->NewGlobalRef(local));
                    if (android::jni_failed(*env) || class_ == nullptr)
                        return fail(error);
                    const auto constructor { env->GetMethodID(class_, "<init>", "()V") };
                    if (android::jni_failed(*env) || constructor == nullptr)
                        return fail(error);
                    open_ = env->GetMethodID(class_, "open", "(Ljava/lang/String;IILjava/lang/String;)Ljava/lang/String;");
                    if (android::jni_failed(*env) || open_ == nullptr)
                        return fail(error);
                    receive_ = env->GetMethodID(class_, "receive", "()[B");
                    if (android::jni_failed(*env) || receive_ == nullptr)
                        return fail(error);
                    send_ = env->GetMethodID(class_, "send", "([BZ)V");
                    if (android::jni_failed(*env) || send_ == nullptr)
                        return fail(error);
                    close_ = env->GetMethodID(class_, "close", "(I[B)V");
                    if (android::jni_failed(*env) || close_ == nullptr)
                        return fail(error);
                    shutdown_ = env->GetMethodID(class_, "shutdown", "()V");
                    if (android::jni_failed(*env) || shutdown_ == nullptr)
                        return fail(error);
                    const auto object { env->NewObject(class_, constructor) };
                    if (android::jni_failed(*env) || object == nullptr)
                        return fail(error);
                    object_ = env->NewGlobalRef(object);
                    if (android::jni_failed(*env) || object_ == nullptr)
                        return fail(error);
                }
                // URL은 URI 규칙대로 ASCII-escape한 값이다. Modified UTF-8의 보충 평면 차이를 피한다.
                for (const auto character : request.url)
                    if (character >= 128)
                        return fail(error);
                const auto url { env->NewStringUTF(reinterpret_cast<const char*>(request.url.c_str())) };
                if (android::jni_failed(*env) || url == nullptr)
                    return fail(error);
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
                if (android::jni_failed(*env) || headers == nullptr)
                    return fail(error);
                const auto selected { static_cast<jstring>(env->CallObjectMethod(object_, open_, url, static_cast<jint>(request.connect_timeout.count()), static_cast<jint>(limit), headers)) };
                if (android::jni_failed(*env))
                    return fail(error);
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
                if (android::jni_failed(*env))
                    return fail(error);
                // 전송부는 keepalive에 답이 없어 끊었으면 예외 대신 null을 돌려준다.
                if (data == nullptr)
                    return timed_out(u8"The WebSocket peer stopped responding.", error);
                const auto length { env->GetArrayLength(data) };
                if (android::jni_failed(*env) || length < 1)
                    return fail(error);
                jbyte kind {};
                env->GetByteArrayRegion(data, 0, 1, &kind);
                if (android::jni_failed(*env))
                    return fail(error);
                // 종료 코드는 두 바이트다. 데이터가 한도까지 찼어도 종료 프레임은 별도로 받는다.
                const auto size { static_cast<std::size_t>(length - 1) };
                if (kind == 8)
                {
                    if (size == 1 || size > 125)
                        return fail(error);
                }
                else if ((kind != 1 && kind != 2) || size > limit)
                    return fail(error);
                packet.bytes.resize(size);
                if (size != 0)
                {
                    env->GetByteArrayRegion(data, 1, length - 1, reinterpret_cast<jbyte*>(packet.bytes.data()));
                    if (android::jni_failed(*env))
                        return fail(error);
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
                const auto length { env.GetStringLength(text) };
                if (android::jni_failed(env) || length < 0)
                    return fail(error);
                std::u16string units(static_cast<std::size_t>(length), u'\0');
                if (length != 0)
                {
                    env.GetStringRegion(text, 0, length, reinterpret_cast<jchar*>(units.data()));
                    if (android::jni_failed(env))
                        return fail(error);
                }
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
                if (android::jni_failed(*env) || data == nullptr)
                    return fail(error);
                if (bytes.empty() == false)
                {
                    env->SetByteArrayRegion(data, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
                    if (android::jni_failed(*env))
                        return fail(error);
                }
                if (kind <= 2)
                    env->CallVoidMethod(object_, send_, data, static_cast<jboolean>(kind == 1));
                else
                    env->CallVoidMethod(object_, close_, static_cast<jint>(kind), data);
                return android::jni_failed(*env) == false || fail(error);
            }
            static bool timed_out(const std::u8string_view message, http_error& error)
            {
                error = { .kind = http_error_kind::timed_out, .message = std::u8string { message } };
                return false;
            }
            static bool fail(http_error& error)
            {
                error = { .kind = http_error_kind::system_error, .message = u8"Android WebSocket operation failed. Include the luil Java transport in the APK." };
                return false;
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

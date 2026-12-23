#include "android/main_thread.h"

#include "android/java_vm.h"

#include <game-activity/GameActivity.h>

#include <android/log.h>
#include <android/looper.h>

#include <sys/eventfd.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

namespace luil::android {
    namespace {
        // 지금 Activity의 메인 thread 다리다. 다리는 프로세스에 하나다.
        struct main_thread_bridge
        {
            std::mutex mutex {};
            GameActivity* activity { nullptr };
            ALooper* looper { nullptr };
            int wake_fd { -1 };
            std::deque<main_thread_work> pending {};
            // glue가 단 `onDestroy`다. 다리를 거둔 뒤 그것으로 넘긴다.
            void (*glue_destroy)(GameActivity*) { nullptr };
            // 다리를 놓지 않은 둘째 Activity들이다. 그 `android_main`이 `consume_duplicate_activity`로 가져간다.
            std::vector<const GameActivity*> duplicates {};
        };

        main_thread_bridge bridge {};
        std::atomic<bool> warned_missing { false };

        // 메인 looper가 깨우기 fd를 보고 부른다. 쌓인 일을 이 thread에서 돈다.
        int drain_pending(const int fd, const int events, void*)
        {
            std::uint64_t count { 0 };
            static_cast<void>(read(fd, &count, sizeof(count)));
            if ((events & (ALOOPER_EVENT_ERROR | ALOOPER_EVENT_HANGUP)) != 0)
                return 0;

            std::deque<main_thread_work> work {};
            GameActivity* activity { nullptr };
            {
                std::lock_guard lock { bridge.mutex };
                work.swap(bridge.pending);
                activity = bridge.activity;
            }
            if (activity == nullptr || activity->env == nullptr)
                return 1;
            for (main_thread_work& item : work)
            {
                item(*activity->env, activity->javaGameActivity);
                activity->env->ExceptionClear();
            }
            return 1;
        }

        // 놓은 다리의 fd와 looper를 거둔다. `bridge.mutex`를 쥐고 메인 thread에서 부른다.
        void release_bridge()
        {
            if (bridge.looper != nullptr && bridge.wake_fd >= 0)
                ALooper_removeFd(bridge.looper, bridge.wake_fd);
            if (bridge.wake_fd >= 0)
                close(bridge.wake_fd);
            if (bridge.looper != nullptr)
                ALooper_release(bridge.looper);
            bridge.activity = nullptr;
            bridge.looper = nullptr;
            bridge.wake_fd = -1;
            bridge.pending.clear();
        }

        // Activity가 지기 전에 다리를 거둔다. 메인 thread에서 불린다.
        void detach_bridge(GameActivity* const activity)
        {
            void (*glue_destroy)(GameActivity*) { nullptr };
            {
                std::lock_guard lock { bridge.mutex };
                if (bridge.activity == activity)
                    release_bridge();
                glue_destroy = bridge.glue_destroy;
            }
            if (glue_destroy != nullptr)
                glue_destroy(activity);
        }

        void attach_bridge(GameActivity* const activity)
        {
            ALooper* const looper { ALooper_forThread() };
            const int wake_fd { eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK) };
            if (looper == nullptr || wake_fd < 0 || ALooper_addFd(looper, wake_fd, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT, &drain_pending, nullptr) != 1)
            {
                if (wake_fd >= 0)
                    close(wake_fd);
                __android_log_print(ANDROID_LOG_ERROR, "luil", "Failed to set up the main thread bridge.");
                return;
            }
            ALooper_acquire(looper);

            std::lock_guard lock { bridge.mutex };
            // 끝나는 중인 앞 Activity의 다리가 남아 있으면 먼저 거둔다. 그 `onDestroy`는 새 다리를 건드리지 않는다.
            release_bridge();
            bridge.activity = activity;
            bridge.looper = looper;
            bridge.wake_fd = wake_fd;
        }

        // Activity가 끝나는 중인가. 끝낸 직후 다시 띄우면 앞 Activity의 `onDestroy`보다 새 Activity가 먼저 선다.
        // 읽지 못하면 끝나는 중으로 본다 — 새 Activity를 잘못 끝내면 앱이 열리지 않는다.
        [[nodiscard]] bool is_finishing(JNIEnv& env, const jobject activity)
        {
            const jni_local_frame frame { env };
            if (frame.pushed() == false)
                return true;
            const jclass type { env.GetObjectClass(activity) };
            if (jni_failed(env) || type == nullptr)
                return true;
            const jmethodID method { env.GetMethodID(type, "isFinishing", "()Z") };
            if (jni_failed(env) || method == nullptr)
                return true;
            const jboolean finishing { env.CallBooleanMethod(activity, method) };
            return jni_failed(env) || finishing == JNI_TRUE;
        }

        // `activity`가 살아 있는 Activity를 두고 선 둘째면 적어 두고 참이다. 메인 thread에서 불린다.
        [[nodiscard]] bool note_duplicate(GameActivity* const activity)
        {
            jobject current { nullptr };
            {
                std::lock_guard lock { bridge.mutex };
                // 지운 Activity의 주소가 다시 쓰일 수 있다.
                std::erase(bridge.duplicates, activity);
                if (bridge.activity != nullptr)
                    current = bridge.activity->javaGameActivity;
            }
            // 앞 Activity는 이 thread에서만 지므로 잠금 밖에서 물어도 살아 있다.
            if (current == nullptr || activity->env == nullptr || is_finishing(*activity->env, current))
                return false;
            std::lock_guard lock { bridge.mutex };
            bridge.duplicates.push_back(activity);
            return true;
        }

        // glue가 단 `onDestroy`를 감싼다. 콜백은 메인 thread에서만 읽고 쓰이므로 엇갈리지 않는다.
        void wrap_destroy(GameActivity* const activity)
        {
            std::lock_guard lock { bridge.mutex };
            if (bridge.activity != activity)
                return;
            bridge.glue_destroy = activity->callbacks->onDestroy;
            activity->callbacks->onDestroy = &detach_bridge;
        }
    }

    bool post_to_main_thread(main_thread_work work)
    {
        {
            // 쓰기까지 잠금 안에서 한다. 놓고 쓰면 그 사이 `detach_bridge`가 fd를 닫고, 그 번호를
            // 다른 thread가 다시 받아 엉뚱한 파일·소켓에 쓸 수 있다. eventfd는 non-blocking이다.
            std::lock_guard lock { bridge.mutex };
            if (bridge.activity != nullptr && bridge.wake_fd >= 0)
            {
                bridge.pending.push_back(std::move(work));
                const std::uint64_t one { 1 };
                return write(bridge.wake_fd, &one, sizeof(one)) == static_cast<ssize_t>(sizeof(one));
            }
        }
        if (warned_missing.exchange(true) == false)
            __android_log_print(ANDROID_LOG_WARN, "luil", "The main thread bridge is not set up; the app must link luil::luil, which wraps GameActivity_onCreate.");
        return false;
    }

    bool consume_duplicate_activity(const GameActivity* const activity)
    {
        std::lock_guard lock { bridge.mutex };
        return std::erase(bridge.duplicates, activity) > 0;
    }
}

// glue의 생성 함수다. 링크가 `--wrap=GameActivity_onCreate`로 GameActivity의 부름을 아래로 돌린다.
extern "C" GameActivity_createFunc __real_GameActivity_onCreate;

// GameActivity가 메인 thread에서 부르는 생성 함수를 먼저 받는다. 메인 looper에 다리를 놓고 glue의 것으로
// 넘긴다. 다리가 먼저인 이유는 glue가 그 안에서 앱의 `android_main` thread를 띄우고, 그 thread가 곧바로
// 일을 넘길 수 있어서다.
//  - 살아 있는 Activity를 두고 선 둘째에는 다리를 놓지 않는다. glue의 생성은 그대로 지나 그 `android_main`의
//    `run_application`이 둘째를 끝낸다.
extern "C" void __wrap_GameActivity_onCreate(GameActivity* const activity, void* const saved_state, const size_t saved_state_size)
{
    if (luil::android::note_duplicate(activity) == false)
        luil::android::attach_bridge(activity);
    // 다른 앱을 여는 Intent(`open_url`)가 쓸 Application이다. 메인 thread의 JNIEnv가 확실한 첫 자리다.
    if (activity->env != nullptr)
        luil::android::set_application_context(*activity->env, activity->javaGameActivity);
    __real_GameActivity_onCreate(activity, saved_state, saved_state_size);
    luil::android::wrap_destroy(activity);
}
